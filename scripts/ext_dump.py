# Minidump of a running process taken from outside (same user, no admin rights), e.g. the game hung or
# stuck in a crash handler: python scripts/ext_dump.py <pid> <out.dmp>; read it with minidump_threads.py / minidump_stack.py.
import ctypes, sys
from ctypes import wintypes as W
k32 = ctypes.WinDLL('kernel32', use_last_error=True)
dbg = ctypes.WinDLL('dbghelp', use_last_error=True)
pid, out = int(sys.argv[1]), sys.argv[2]
k32.OpenProcess.restype = W.HANDLE
h = k32.OpenProcess(0x0400 | 0x0010 | 0x0040, False, pid)   # QUERY_INFORMATION | VM_READ | DUP_HANDLE
if not h: sys.exit('OpenProcess failed %d' % ctypes.get_last_error())
k32.CreateFileW.restype = W.HANDLE
f = k32.CreateFileW(out, 0x40000000, 0, None, 2, 0x80, None)
# ThreadInfo | UnloadedModules | HandleData | IndirectlyReferencedMemory | ProcessThreadData | FullMemoryInfo
t = 0x1000 | 0x20 | 0x4 | 0x40 | 0x100 | 0x800
ok = dbg.MiniDumpWriteDump(h, pid, f, t, None, None, None)
err = ctypes.get_last_error()
k32.CloseHandle(f)
print('ok' if ok else 'FAILED %08X' % (err & 0xFFFFFFFF), out)
