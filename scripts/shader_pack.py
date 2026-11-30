"""Write <shader cache>/shaders.pack from the .dxbc files of a shader cache folder (toolkit patch #94).

    python scripts/shader_pack.py <shader_cache folder>

The game writes this file by itself at the end of a launch that had to read .dxbc files one by one; this
does the same from outside, so that the NEXT launch is already the fast one (a cold disk took 51 s for
8 011 files). Format: "SCPK1" + 3 NUL bytes, u32 count, then per shader u64 key (the hexadecimal number
the file name starts with), u32 size, the bytes. Same rule as the game: the first file of a key wins.
Nothing is overwritten unless the pack already exists (it is then rebuilt whole); the .dxbc files stay.
"""
import os, struct, sys, time

folder = sys.argv[1]
t0 = time.time()
seen, out = set(), []
for name in sorted(os.listdir(folder), key=str.lower):
    if not name.lower().endswith('.dxbc') or '_' not in name:
        continue
    try:
        key = int(name.split('_', 1)[0], 16)
    except ValueError:
        continue
    if not key or key in seen:
        continue
    data = open(os.path.join(folder, name), 'rb').read()
    if not data:
        continue
    seen.add(key)
    out.append(struct.pack('<QI', key, len(data)) + data)
tmp = os.path.join(folder, 'shaders.pack.tmp')
with open(tmp, 'wb') as f:
    f.write(b'SCPK1' + bytes(3) + struct.pack('<I', len(out)))
    for rec in out:
        f.write(rec)
os.replace(tmp, os.path.join(folder, 'shaders.pack'))
print('%d shaders, %.1f MB, %.1f s' % (len(out), sum(len(r) for r in out) / 1e6, time.time() - t0))
