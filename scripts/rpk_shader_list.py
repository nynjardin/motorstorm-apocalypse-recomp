"""Every shader program of MotorStorm: Apocalypse, read from the resource packs (.rpk) inside the game's archives.
usage: rpk_shader_list.py <archive.psarc> [<archive.psarc> ...] [--out list.bin] [--compare variants.bin] [--only regex]

Walks every .rpk of the archives (ms3.psarc, then the ms3patchv01xx.psarc updates), reads each pack's directory and the
body of every shader object (type 0x1D, "SHO") not seen yet (same 6-byte id = same object), and takes the RSX microcode
out of it. Layout of a SHO entry (big-endian; P = 0x18, the "SHO" tag):
   P+0x07  u8 kind: 0 = vertex program, 1 = fragment program
   P+0x16  u16 offset from P of the sub-header S
   vertex:   S+0x00 u16 instruction count (16 bytes each), S+0x12 u16 offset of the microcode from S;
             each 32-bit word is byte-reversed against what the D3D12 backend hashes and decompiles
   fragment: S+0x00 u32 microcode bytes, S+0x08 u32 SET_SHADER_CONTROL word, S+0x10 u32 offset of the microcode from S;
             same byte order as the backend reads from guest memory
--out      writes the programs in the format of <shader cache>/variants.bin (toolkit patches #84 / #87: RSX_PREWARM_LIST
           replays it at launch): one 'VVP1' record per vertex program; one 'VFP1' record per fragment program with the
           DEFAULT inputs (no cube / shadow / gamma / unnormalised unit; control word = the file's, bits 0x4E). The file holds game microcode:
           keep it on the player's disk (E:\\ms_perf\\scratch here), never in the repository.
--compare  tells how many programs of a recorded variants.bin are among them (vertex: whole microcode; fragment: length
           and first 32 bytes, the title patches constants into the rest), and prints the file's control word next to
           the recorded one for the first matches.
Nothing of the game is modified."""
import collections
import os
import re
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rpk_lib
import variants_list as vl


class Psarc:
    """Read-only PSARC (zlib) with random access inside a file (blocks are independent)."""

    def __init__(self, path):
        self.f = open(path, 'rb')
        magic, ver, comp, toc_len, esz, n, self.bs, flags = struct.unpack('>4sI4sIIIII', self.f.read(32))
        if magic != b'PSAR' or comp != b'zlib':
            raise SystemExit('%s: not a zlib PSARC' % path)
        toc = self.f.read(toc_len - 32)
        self.ent = []
        for i in range(n):
            e = toc[i * esz:(i + 1) * esz]
            blk, = struct.unpack_from('>I', e, 16)
            self.ent.append((blk, int.from_bytes(e[20:25], 'big'), int.from_bytes(e[25:30], 'big')))
        w = 2 if self.bs <= 0x10000 else 3 if self.bs <= 0x1000000 else 4
        tab = toc[n * esz:]
        self.bsz = [int.from_bytes(tab[i:i + w], 'big') for i in range(0, len(tab) - w + 1, w)]
        self._starts = {}
        self.names = ['<manifest>'] + self.read(0, 0, self.ent[0][1]).decode('latin-1').split('\n')

    def _block_offsets(self, i):
        """File offset of every compressed block of entry i."""
        if i not in self._starts:
            blk, size, off = self.ent[i]
            nb = (size + self.bs - 1) // self.bs
            pos = off; st = []
            for k in range(nb):
                st.append(pos)
                z = self.bsz[blk + k]
                pos += z if z else self.bs
            self._starts = {i: st}                    # one entry cached: packs are read one after the other
        return self._starts[i]

    def read(self, i, start, length):
        blk, size, off = self.ent[i]
        if start >= size:
            return b''
        length = min(length, size - start)
        st = self._block_offsets(i)
        out = bytearray()
        k = start // self.bs
        while len(out) < (start % self.bs) + length and k < len(st):
            z = self.bsz[blk + k]
            self.f.seek(st[k])
            raw = self.f.read(z if z else self.bs)
            plain = min(self.bs, size - k * self.bs)
            if z == 0 or len(raw) == plain:
                out += raw                             # stored
            else:
                try:
                    out += zlib.decompress(raw)
                except zlib.error:
                    out += raw
            k += 1
        s = start % self.bs
        return bytes(out[s:s + length])


def swap32(b):
    return b''.join(b[i:i + 4][::-1] for i in range(0, len(b) - 3, 4))


def sho_program(body):
    """(kind, microcode as the backend sees it, control word) of a SHO entry, or None."""
    P = 0x18
    if len(body) < P + 0x20 or body[P:P + 3] != b'SHO':
        return None
    kind = body[P + 7]
    S = P + struct.unpack_from('>H', body, P + 0x16)[0]
    if S + 0x18 > len(body):
        return None
    if kind == 0:
        n, = struct.unpack_from('>H', body, S)
        uoff, = struct.unpack_from('>H', body, S + 0x12)
        uc = body[S + uoff:S + uoff + 16 * n]
        if n == 0 or len(uc) != 16 * n:
            return None
        return 0, swap32(uc), 0
    if kind == 1:
        ulen, _, ctrl, _, uoff = struct.unpack_from('>5I', body, S)
        uc = body[S + uoff:S + uoff + ulen]
        if ulen == 0 or ulen % 16 or len(uc) != ulen:
            return None
        return 1, uc, ctrl
    return None


def fnv64(*parts):
    h = 1469598103934665603
    for p in parts:
        for c in p:
            h = ((h ^ c) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h or 1


def main():
    args = [a for a in sys.argv[1:]]
    def opt(name):
        if name in args:
            i = args.index(name); v = args[i + 1]; del args[i:i + 2]; return v
        return None
    out = opt('--out'); compare = opt('--compare'); only = opt('--only')
    rx = re.compile(only, re.I) if only else None
    if not args:
        raise SystemExit(__doc__)
    seen = set(); vps = {}; fps = {}; stats = collections.Counter(); ctrls = collections.Counter()
    for path in args:
        a = Psarc(path)
        for i, nm in enumerate(a.names[1:], 1):
            if i >= len(a.ent) or not nm.lower().endswith('.rpk') or (rx and not rx.search(nm)):
                continue
            size = a.ent[i][1]
            if size < 0x100:
                continue
            head = a.read(i, 0, 0x10000)
            if head[:8] != b'EVOSBIG ':
                continue
            need = rpk_lib.header_extent(head)
            if need > len(head):
                head = a.read(i, 0, need)
            try:
                names, recs = rpk_lib.parse_head(head)
            except struct.error:
                stats['packs unparsed'] += 1
                continue
            stats['packs'] += 1
            for r in recs:
                if r[0] != 0x1D:
                    continue
                stats['shader entries'] += 1
                if r[1] in seen:
                    continue
                seen.add(r[1])
                body = a.read(i, r[3], r[2])
                p = sho_program(body)
                if not p:
                    stats['objects not understood'] += 1
                    continue
                kind, uc, ctrl = p
                if kind == 0:
                    vps.setdefault(uc, r[1])
                else:
                    fps.setdefault(uc, (r[1], ctrl)); ctrls['%08X' % (ctrl & 0x00FFFFFF)] += 1
    print('%d packs (%d unparsed), %d shader entries, %d unique ids (%d not understood)' % (
        stats['packs'], stats['packs unparsed'], stats['shader entries'], len(seen), stats['objects not understood']))
    print('%d distinct vertex programs (%d KB), %d distinct fragment programs (%d KB)' % (
        len(vps), sum(map(len, vps)) // 1024, len(fps), sum(map(len, fps)) // 1024))
    print('control words of the fragment programs (low 24 bits):', ctrls.most_common(6))

    if compare:
        fp_index = collections.defaultdict(list)
        for uc, (ident, ctrl) in fps.items():
            fp_index[(len(uc), uc[:32])].append((ident, ctrl))
        nv = fv = nf = ff = 0; shown = 0; seen_fp = set()
        for magic, body, h in vl.read_records(compare):
            if magic == vl.VAR_MAGIC_VP:
                n, = struct.unpack_from('<I', body, 0)
                nv += 1; fv += body[4:4 + n] in vps
            else:
                f = struct.unpack_from(vl.FP_FMT, body, 0)
                ulen, code, ctrl, fp_ctrl, shsz = f[0], f[1], f[2], f[3], f[9]
                if code in seen_fp:
                    continue
                seen_fp.add(code)
                uc = body[vl.FP_SZ + shsz:vl.FP_SZ + shsz + ulen]
                nf += 1
                hit = fp_index.get((len(uc), uc[:32]))
                if hit:
                    ff += 1
                    if shown < 8:
                        shown += 1
                        print('   fragment %08X: file control %08X, recorded ctrl %08X fp_ctrl %08X' % (code, hit[0][1], ctrl, fp_ctrl))
        print('recorded programs found in the packs: vertex %d of %d, fragment %d of %d' % (fv, nv, ff, nf))

    if out:
        with open(out, 'wb') as f:
            for uc in vps:
                pl = struct.pack('<I', len(uc))
                f.write(struct.pack('<IIQ', vl.VAR_MAGIC_VP, 16 + 4 + len(uc), fnv64(pl, uc)) + pl + uc)
            for uc, (ident, ctrl) in fps.items():
                c = ctrl & 0x4E                           # what the backend keeps of the word: export register bit, depth export bits
                vf = struct.pack(vl.FP_FMT, len(uc), 0, c, c, 0, 0, 0, 0, 0, 16 * 4, 0, 0, *([0] * 48), *([0] * 16))
                sh = bytes(16 * 4)
                f.write(struct.pack('<IIQ', vl.VAR_MAGIC_FP, 16 + len(vf) + len(sh) + len(uc), fnv64(vf, sh, uc)) + vf + sh + uc)
        print('wrote %s (%d bytes)' % (out, os.path.getsize(out)))


main()
