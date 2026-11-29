"""EVOSBIG resource pack (.rpk) directory parser of MotorStorm: Apocalypse (layout: see rpk_dir.py / rpk_entries.py).
parse_head(data) -> (names, entries); `data` must hold the header block (0x26 + the size at 0x1E), not the whole pack.
An entry is (type, id_hex, size, file_offset, name_offsets, second_list, refs)."""
import struct


def header_extent(data):
    """Bytes to read to hold the header block (needs the first 0x26 bytes)."""
    hsize, hoff = struct.unpack_from('>II', data, 0x1E)
    return hoff + hsize


def parse_head(d):
    hsize, hoff = struct.unpack_from('>II', d, 0x1E)
    blk_end = hoff + hsize
    names_start = hoff + 0x34
    pos = names_start
    names = {}
    while True:
        e = d.find(b'\x00', pos)
        if e < 0:
            break
        s = d[pos:e]
        if s and not all(32 <= c < 127 for c in s):
            break
        names[pos - names_start] = s.decode()
        pos = e + 1
    table_start = pos

    def parse(p):
        t, = struct.unpack_from('>H', d, p)
        ident = d[p + 2:p + 8].hex()
        size, off = struct.unpack_from('>II', d, p + 8)
        if t > 0xFF or off > (1 << 40) or size > (1 << 31):
            return None
        q = p + 16
        k, = struct.unpack_from('>H', d, q); q += 2
        if k > 20000 or q + 8 * k + 4 > blk_end:
            return None
        refs = [(struct.unpack_from('>H', d, q + 8 * i)[0], d[q + 8 * i + 2:q + 8 * i + 8].hex()) for i in range(k)]
        q += 8 * k
        n, = struct.unpack_from('>H', d, q); q += 2
        if n > 4000 or q + 4 * n + 2 > blk_end:
            return None
        a = list(struct.unpack_from('>%dI' % n, d, q)); q += 4 * n
        m, = struct.unpack_from('>H', d, q); q += 2
        if m > 4000 or q + 4 * m > blk_end:
            return None
        b = list(struct.unpack_from('>%dI' % m, d, q)); q += 4 * m
        return (t, ident, size, off, a, b, refs), q

    p0 = None
    for p in range(table_start - 24, table_start + 64):
        q = p
        ok = 0
        for _ in range(6):
            try:
                r = parse(q)
            except struct.error:
                r = None
            if not r:
                break
            q = r[1]
            ok += 1
        if ok == 6:
            p0 = p
            break
    recs = []
    if p0 is None:
        return names, recs
    p = p0
    while p + 20 < blk_end:
        try:
            r = parse(p)
        except struct.error:
            r = None
        if not r:
            break
        recs.append(r[0])
        p = r[1]
    return names, recs
