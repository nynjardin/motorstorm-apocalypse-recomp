"""Name the stacks of the "[stall]" reports of a run log (port/stall_watch.cpp, PORT_STALL_WATCH).

    python scripts/stall_resolve.py <run.log> [--map <exe's .map>] [--all]

Each "[stall]   <thread> ... | +RVA +RVA ..." line is printed again with the symbol of every RVA (nearest public of the
linker map at or below it, the offset inside it dropped): frame 0 is where the thread is, the rest are its callers inside
the exe, innermost first. A guest thread's stack is a chain of lifted functions (func_00ABCDEF = the game's function at
that address), so it names the game code that waits or computes. The other "[stall]" lines (the first line of a report,
the guest lr lines "[WATCHDOG]", "frame after") are printed as they are. Threads that are idle in a wait and used no CPU
are left out unless --all. The map must be the one of the exe that wrote the log
(default: E:/ms_perf/build106_pgo/MotorStormApocalypse.map, the 1.06 build tree).
"""
import argparse
import bisect
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from samp_resolve import load_map  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('log')
    ap.add_argument('--map', default='E:/ms_perf/build106_pgo/MotorStormApocalypse.map')
    ap.add_argument('--all', action='store_true')
    a = ap.parse_args()
    rvas, names = load_map(a.map)

    def sym(tok):
        if not tok.startswith('+'):
            return tok                       # another module: name+offset as printed
        try:
            r = int(tok[1:], 16)
        except ValueError:
            return tok
        i = bisect.bisect_right(rvas, r) - 1
        return names[i] if i >= 0 else tok

    in_report = False
    with open(a.log, 'r', encoding='latin-1') as f:
        for line in f:
            line = line.rstrip('\n')
            if line.startswith('[stall]'):
                in_report = True
                m = re.match(r'(\[stall\]   .*?\|)(.*)$', line)
                if not m:
                    print(line)
                    continue
                head, toks = m.group(1), m.group(2).split()
                cpu = re.search(r'cpu\s+(\d+) %', head)
                if not a.all and cpu and int(cpu.group(1)) == 0 and 'waiting' in head and '(no name)' in head:
                    continue
                out, prev = [], None
                for t in toks:
                    s = sym(t)
                    if s != prev:
                        out.append(s)
                    prev = s
                print(head, ' < '.join(out))
            elif in_report and line.startswith('[WATCHDOG]'):
                print(line)
            else:
                in_report = False


if __name__ == '__main__':
    main()
