"""Read <shader cache>/variants.bin (RSX_VARIANT_LOG, toolkit patch #84) and print statistics or the shippable list.
usage: variants_list.py <variants.bin> [--list out.txt]

variants.bin holds game microcode (it stays on the player's disk). --list writes one text line per variant with hashes and
numbers only (no game data), which a launch can replay against the player's own .rpk files:
   VP <fnv32 of the microcode> <length>
   FP <code hash> <length> <ctrl> <fp_ctrl> <cube> <unnorm> <texofs> <shadow flag> <gamma 16 bytes hex> <shadow descs hex> [<unnorm dims>]
Records (little-endian): VarHdr {u32 magic, u32 total, u64 hash}; 'VVP1': u32 len + microcode;
'VFP1': VarFp {12 x u32: ucode_len, code_hash, ctrl, fp_ctrl, cube_mask, unnorm_mask, texofs, shadow_key, vmask, shadow_sz,
gamma_key, pad; u32 unnorm_dim[16][3]; u8 gamma[16]} + shadow_sz bytes + microcode."""
import sys, struct, collections

VAR_MAGIC_FP, VAR_MAGIC_VP = 0x31504656, 0x31505656
FP_FMT = '<12I48I16B'
FP_SZ = struct.calcsize(FP_FMT)


def fnv32(b):
    h = 2166136261
    for c in b:
        h = ((h ^ c) * 16777619) & 0xFFFFFFFF
    return h or 1


def read_records(path):
    d = open(path, 'rb').read()
    p = 0
    while p + 16 <= len(d):
        magic, total, h = struct.unpack_from('<IIQ', d, p)
        if magic not in (VAR_MAGIC_FP, VAR_MAGIC_VP) or total < 16 or p + total > len(d):
            print('stopped at offset %d (torn or foreign record)' % p, file=sys.stderr)
            break
        yield magic, d[p + 16:p + total], h
        p += total


def main():
    path = sys.argv[1]
    out = sys.argv[sys.argv.index('--list') + 1] if '--list' in sys.argv else None
    nvp = nfp = 0
    fp_codes = collections.Counter(); vp_codes = set(); lines = []
    ulen_fp = ulen_vp = 0
    for magic, body, h in read_records(path):
        if magic == VAR_MAGIC_VP:
            n, = struct.unpack_from('<I', body, 0)
            uc = body[4:4 + n]
            nvp += 1; ulen_vp += n; vp_codes.add(fnv32(uc))
            lines.append('VP %08x %d' % (fnv32(uc), n))
        else:
            f = struct.unpack_from(FP_FMT, body, 0)
            ulen, code_hash, ctrl, fp_ctrl, cube, unnorm, texofs, shadow_key, vmask, shadow_sz, gamma_key, _ = f[:12]
            dims = f[12:60]; gamma = bytes(f[60:76])
            shadow = body[FP_SZ:FP_SZ + shadow_sz]
            nfp += 1; ulen_fp += ulen; fp_codes[code_hash] += 1
            ln = 'FP %08x %d %08x %08x %08x %08x %08x %d %s %s' % (
                code_hash, ulen, ctrl, fp_ctrl, cube, unnorm, texofs, shadow_key, gamma.hex(), shadow.hex())
            if unnorm:
                ln += ' ' + ' '.join('%x' % x for x in dims)
            lines.append(ln)
    print('%d vertex variants (%d distinct programs, %d bytes of microcode), %d fragment variants (%d distinct programs, %d bytes)' % (
        nvp, len(vp_codes), ulen_vp, nfp, len(fp_codes), ulen_fp))
    if fp_codes:
        print('fragment programs with the most variants:', fp_codes.most_common(5))
    if out:
        with open(out, 'w') as o:
            o.write('\n'.join(lines) + '\n')
        print('%d lines written to %s' % (len(lines), out))


if __name__ == "__main__":
    main()
