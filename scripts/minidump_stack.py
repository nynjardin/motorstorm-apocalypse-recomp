# Minidump autopsy without a debugger: exception record, faulting thread's registers, and the
# return addresses found on its stack, named with the linker .map of the exe.
#   python scripts/minidump_stack.py <dump> <map> [max_slots]
import struct, sys, bisect, re

dump_path, map_path = sys.argv[1], sys.argv[2]
max_slots = int(sys.argv[3]) if len(sys.argv) > 3 else 4000
f = open(dump_path, 'rb')

def rd(off, n):
    f.seek(off)
    return f.read(n)

sig, ver, nstreams, dir_rva = struct.unpack('<IIII', rd(0, 16))
assert sig == 0x504D444D, hex(sig)
streams = {}
for i in range(nstreams):
    t, size, rva = struct.unpack('<III', rd(dir_rva + 12 * i, 12))
    streams[t] = (size, rva)

# modules
mods = []
size, rva = streams[4]
(n,) = struct.unpack('<I', rd(rva, 4))
for i in range(n):
    m = rd(rva + 4 + 108 * i, 108)
    base, msize, _chk, _ts, name_rva = struct.unpack('<QIIII', m[:24])
    (ln,) = struct.unpack('<I', rd(name_rva, 4))
    name = rd(name_rva + 4, ln).decode('utf-16le')
    mods.append((base, msize, name.split(chr(92))[-1]))
mods.sort()

def mod_of(a):
    for base, msize, name in mods:
        if base <= a < base + msize:
            return base, name
    return None

# memory: Memory64List (full dump) or MemoryList
regions = []
if 9 in streams:
    size, rva = streams[9]
    n, base_rva = struct.unpack('<QQ', rd(rva, 16))
    off = base_rva
    raw = rd(rva + 16, 16 * n)
    for i in range(n):
        start, dsize = struct.unpack('<QQ', raw[16 * i:16 * i + 16])
        regions.append((start, dsize, off))
        off += dsize
elif 5 in streams:
    size, rva = streams[5]
    (n,) = struct.unpack('<I', rd(rva, 4))
    for i in range(n):
        start, dsize, drva = struct.unpack('<QII', rd(rva + 4 + 16 * i, 16))
        regions.append((start, dsize, drva))
regions.sort()
starts = [r[0] for r in regions]

def mem(a, n):
    i = bisect.bisect_right(starts, a) - 1
    if i < 0:
        return None
    start, dsize, off = regions[i]
    if a + n > start + dsize:
        return None
    return rd(off + (a - start), n)

# map symbols of the exe (preferred load address + rva columns: " 0001:00000000  name  00000001400010000 ...")
syms = []
pref = None
for line in open(map_path, 'r', errors='replace'):
    m = re.match(r'\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{16})\s', line)
    if m:
        syms.append((int(m.group(2), 16), m.group(1)))
    elif pref is None:
        m2 = re.search(r'Preferred load address is ([0-9a-fA-F]+)', line)
        if m2:
            pref = int(m2.group(1), 16)
syms.sort()
saddr = [s[0] for s in syms]
exe = [m for m in mods if m[2].lower().startswith('motorstorm')][0]

def name(a):
    mo = mod_of(a)
    if not mo:
        return None
    base, mname = mo
    if base == exe[0] and pref is not None:
        va = a - base + pref
        i = bisect.bisect_right(saddr, va) - 1
        if i >= 0:
            return '%s+0x%X' % (syms[i][1], va - syms[i][0])
    return '%s+0x%X' % (mname, a - base)

# exception
size, rva = streams[6]
tid, _al, code, flags, rec, addr, nparams, _al2 = struct.unpack('<IIIIQQII', rd(rva, 40))
params = struct.unpack('<15Q', rd(rva + 40, 120))
ctx_size, ctx_rva = struct.unpack('<II', rd(rva + 160, 8))
print('exception 0x%08X at 0x%X (%s) thread %d params %s' % (code, addr, name(addr), tid, [hex(p) for p in params[:nparams]]))
ctx = rd(ctx_rva, ctx_size)
regs = struct.unpack('<16Q', ctx[0x78:0x78 + 128])
names = 'rax rcx rdx rbx rsp rbp rsi rdi r8 r9 r10 r11 r12 r13 r14 r15'.split()
rip = struct.unpack('<Q', ctx[0xF8:0x100])[0]
print('rip 0x%X  %s' % (rip, name(rip)))
print(' '.join('%s=%X' % (n_, v) for n_, v in zip(names, regs)))
rsp = regs[4]

# thread names are not in the dump: list every thread's rip for context
size, rva = streams[3]
(n,) = struct.unpack('<I', rd(rva, 4))
print('threads: %d' % n)

print('--- return addresses on the faulting stack (heuristic scan) ---')
shown = 0
for k in range(max_slots):
    b = mem(rsp + 8 * k, 8)
    if b is None:
        break
    (v,) = struct.unpack('<Q', b)
    nm = name(v)
    if nm:
        print('  rsp+%05X  %016X  %s' % (8 * k, v, nm))
        shown += 1
        if shown > 70:
            break
