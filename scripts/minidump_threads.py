# Minidump: for every thread, rip and the first return addresses of its stack that fall in a module
# (exe symbols from the .map). Groups identical summaries.
#   python scripts/minidump_threads.py <dump> <map> [slots] [names_per_thread]
import struct, sys, bisect, re, collections

dump_path, map_path = sys.argv[1], sys.argv[2]
slots = int(sys.argv[3]) if len(sys.argv) > 3 else 1500
per = int(sys.argv[4]) if len(sys.argv) > 4 else 9
f = open(dump_path, 'rb')

def rd(off, n):
    f.seek(off)
    return f.read(n)

sig, ver, nstreams, dir_rva = struct.unpack('<IIII', rd(0, 16))
streams = {}
for i in range(nstreams):
    t, size, rva = struct.unpack('<III', rd(dir_rva + 12 * i, 12))
    streams[t] = (size, rva)

mods = []
size, rva = streams[4]
(n,) = struct.unpack('<I', rd(rva, 4))
for i in range(n):
    m = rd(rva + 4 + 108 * i, 108)
    base, msize, _chk, _ts, name_rva = struct.unpack('<QIIII', m[:24])
    (ln,) = struct.unpack('<I', rd(name_rva, 4))
    mods.append((base, msize, rd(name_rva + 4, ln).decode('utf-16le').split(chr(92))[-1]))
mods.sort()
mstarts = [m[0] for m in mods]

regions = []
starts = []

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
    i = bisect.bisect_right(mstarts, a) - 1
    if i < 0:
        return None
    base, msize, mname = mods[i]
    if not (base <= a < base + msize):
        return None
    if base == exe[0]:
        va = a - base + pref
        k = bisect.bisect_right(saddr, va) - 1
        s = syms[k][1]
        if s.startswith('??_C@') or s.startswith('IID_') or va - syms[k][0] > 0x40000:
            return None           # data, not code
        return '%s+0x%X' % (s, va - syms[k][0])
    return '%s' % mname

size, rva = streams[3]
(n,) = struct.unpack('<I', rd(rva, 4))
groups = collections.OrderedDict()
for i in range(n):
    t = rd(rva + 4 + 48 * i, 48)
    tid, susp, pcl, prio, teb, stk_start, stk_size, stk_rva, ctx_size, ctx_rva = struct.unpack('<IIIIQQIIII', t)
    ctx = rd(ctx_rva, ctx_size)
    rsp = struct.unpack('<Q', ctx[0x98:0xA0])[0]
    rip = struct.unpack('<Q', ctx[0xF8:0x100])[0]
    out = [name(rip) or hex(rip)]
    b = b''
    if stk_start <= rsp < stk_start + stk_size:
        b = rd(stk_rva + (rsp - stk_start), min(8 * slots, stk_start + stk_size - rsp))
    last = None
    for k in range(len(b) // 8):
        (v,) = struct.unpack('<Q', b[8 * k:8 * k + 8])
        nm = name(v)
        if nm and nm != last:
            out.append(nm)
            last = nm
            if len(out) > per:
                break
    key = ' < '.join(out)
    groups.setdefault(key, []).append(tid)
for key, tids in groups.items():
    print('%d thread(s) %s' % (len(tids), tids[:6]))
    print('    ' + key[:900])
