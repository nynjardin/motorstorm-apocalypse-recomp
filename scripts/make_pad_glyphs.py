"""Xbox button pictograms for MotorStorm: Apocalypse (1.06 build): builds port/pad_glyphs_xbox.bin.

    python scripts/make_pad_glyphs.py [--sheet <png>] [--out port/pad_glyphs_xbox.bin]     (needs Pillow >= 11.3)

The title shows PlayStation pictograms (cross, circle, L1, SELECT...): small DXT5 textures of the UI packs
(/ui/art/ui_art_common.rpk, ui_art_common_paused.rpk, ui_art_be.rpk in ms3patchv0106.psarc; texture entry =
43-byte header, width and height at +0x1C / +0x1E, then the raw blocks). With PORT_PAD_GLYPHS=xbox the port
(port/pad_glyphs.cpp, toolkit patch #93) hands the D3D12 backend other bytes when one of them is uploaded,
recognised by the size and a hash of its original bytes. This script reads the originals from the player's
own archive, makes the replacement of each and writes the table:
    "PGLY1\\0\\0\\0", u32 count, then per texture: u32 width, u32 height, u32 bytes, u64 FNV-1a of the original
    bytes, the replacement bytes (same size, DXT5).
Face buttons are drawn from nothing (A green, B red, X blue, Y yellow; cross -> A, circle -> B, square -> X,
triangle -> Y: where XInput puts them). Labelled ones (L1, R2, SELECT...) keep the title's own shape: the light
letters are painted over with the shape's dark colour and the new label is written in their place (LB, RT,
VIEW, MENU). The output therefore holds pieces of the game's art: never commit it (port/*.bin is ignored).
--sheet writes one picture with every original above its replacement, to look at the result.
"""
import argparse, io, os, struct, sys, zlib
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import local_paths
import rpk_lib

HDD_USRDIR = os.path.join(local_paths.update_dir(), '')
PACKS = ['/ui/art/ui_art_common.rpk', '/ui/art/ui_art_common_paused.rpk', '/ui/art/ui_art_be.rpk']
FONT = 'C:/Windows/Fonts/arialbd.ttf'

# name -> ('face', letter, colour) | ('disc', letter) | ('label', text)
A, B, X, Y = (118, 190, 60), (225, 60, 50), (60, 130, 230), (240, 195, 40)
GLYPHS = {
    'button_x': ('face', 'A', A), 'button_circle': ('face', 'B', B),
    'button_square': ('face', 'X', X), 'button_triangle': ('face', 'Y', Y),
    'look_at_x': ('disc', 'A'), 'look_at_circle': ('disc', 'B'),
    'look_at_square': ('disc', 'X'), 'look_at_triangle': ('disc', 'Y'),
    'button_l1': ('label', 'LB'), 'button_r1': ('label', 'RB'), 'button_l2': ('label', 'LT'), 'button_r2': ('label', 'RT'),
    'look_at_l1': ('label', 'LB'), 'look_at_r1': ('label', 'RB'), 'look_at_l2': ('label', 'LT'), 'look_at_r2': ('label', 'RT'),
    'header_button_l1': ('label', 'LB'), 'header_button_r1': ('label', 'RB'),
    'list_item_l1': ('label', 'LB'), 'list_item_r1': ('label', 'RB'),
    'list_item_small_l1': ('label', 'LB'), 'list_item_small_r1': ('label', 'RB'),
    'button_select': ('label', 'VIEW'), 'button_select_32': ('label', 'VIEW'), 'organiser_select_prompt': ('label', 'VIEW'),
    'button_start': ('label', 'MENU'),
    # the controller of the "choose a control method" and options screens (value: where its left edge is)
    'controllerlines': ('pad', 0), 'controllerlines2': ('pad', 164),
}


def psarc_class():
    # the reader of scripts/psarc.py (that file runs its command line on import)
    src = open(os.path.join(HERE, 'psarc.py'), encoding='utf-8').read().split('a = Psarc(sys.argv[1])')[0]
    ns = {}
    exec(compile(src, 'psarc_class', 'exec'), ns)
    return ns['Psarc']


def dds_bytes(w, h, data):
    b = bytearray(128)
    b[0:4] = b'DDS '
    struct.pack_into('<7I', b, 4, 124, 0x81007, h, w, len(data), 0, 1)
    struct.pack_into('<II4s', b, 76, 32, 4, b'DXT5')
    struct.pack_into('<I', b, 108, 0x1000)
    return bytes(b) + data


def decode(w, h, data):
    return Image.open(io.BytesIO(dds_bytes(w, h, data))).convert('RGBA')


def encode(im):
    w4, h4 = (im.width + 3) // 4 * 4, (im.height + 3) // 4 * 4
    if (w4, h4) != im.size:                     # blocks cover the next multiple of 4: repeat the last texels
        big = Image.new('RGBA', (w4, h4))
        big.paste(im.resize((w4, h4), Image.NEAREST).crop((0, 0, w4, h4)))
        big.paste(im, (0, 0))
        im = big
    f = io.BytesIO()
    im.save(f, format='DDS', pixel_format='DXT5')
    return f.getvalue()[128:128 + (w4 // 4) * (h4 // 4) * 16]


def fnv64(b):
    h = 0xCBF29CE484222325
    for c in b:
        h = ((h ^ c) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def fit_font(text, max_w, max_h):
    size = max(6, int(max_h * 1.6))
    while size > 5:
        f = ImageFont.truetype(FONT, size)
        l, t, r, b = f.getbbox(text)
        if r - l <= max_w and b - t <= max_h:
            return f
        size -= 1
    return ImageFont.truetype(FONT, 5)


def centred(dr, box, text, font, fill):
    l, t, r, b = font.getbbox(text)
    x = (box[0] + box[2]) / 2 - (l + r) / 2
    y = (box[1] + box[3]) / 2 - (t + b) / 2
    dr.text((x, y), text, font=font, fill=fill)


def supersample(w, h, paint, k=4):
    im = Image.new('RGBA', (w * k, h * k), (0, 0, 0, 0))
    paint(ImageDraw.Draw(im), w * k, h * k)
    return im.resize((w, h), Image.LANCZOS)


def face(w, h, letter, colour):
    def paint(dr, W, H):
        m = W * 0.03
        # a coloured disc with a white letter: two colours a block, which is what DXT5 keeps clean at 32 x 32
        # (a coloured letter on a dark disc came out blotchy)
        dr.ellipse((m, m, W - m, H - m), fill=tuple(c // 3 for c in colour) + (255,))
        dr.ellipse((m + W * 0.06, m + H * 0.06, W - m - W * 0.06, H - m - H * 0.06), fill=tuple(int(c * 0.82) for c in colour) + (255,))
        centred(dr, (0, 0, W, H), letter, fit_font(letter, W * 0.5, H * 0.5), (255, 255, 255, 255))
    return supersample(w, h, paint)


def disc(orig, letter):
    # the title's own brushed black disc, its white symbol painted over, the letter written in white
    im = orig.copy()
    px = im.load()
    for y in range(im.height):
        for x in range(im.width):
            r, g, b, a = px[x, y]
            if a > 40 and min(r, g, b) > 70:
                px[x, y] = (0, 0, 0, a)

    def paint(dr, W, H):
        centred(dr, (0, 0, W, H), letter, fit_font(letter, W * 0.46, H * 0.46), (255, 255, 255, 255))
    im.alpha_composite(supersample(im.width, im.height, paint))
    return im


def label(orig, text):
    # light, unsaturated texels = the letters: painted with the darkest colour around them, new text in their box
    im = orig.copy()
    px = im.load()
    light = []
    for y in range(im.height):
        for x in range(im.width):
            r, g, b, a = px[x, y]
            if a > 100 and min(r, g, b) > 110 and max(r, g, b) - min(r, g, b) < 50:
                light.append((x, y))
    if not light:
        return None
    x0, x1 = min(p[0] for p in light), max(p[0] for p in light)
    y0, y1 = min(p[1] for p in light), max(p[1] for p in light)
    dark = min((px[x, y][:3] for x in range(x0, x1 + 1) for y in range(y0, y1 + 1) if px[x, y][3] > 200), key=sum, default=(20, 20, 20))
    for y in range(max(0, y0 - 1), min(im.height, y1 + 2)):
        for x in range(max(0, x0 - 1), min(im.width, x1 + 2)):
            r, g, b, a = px[x, y]
            if a > 100 and max(r, g, b) - min(r, g, b) < 50 and min(r, g, b) > sum(dark) / 3 + 12:
                px[x, y] = dark + (a,)
    k = 4
    over = Image.new('RGBA', (im.width * k, im.height * k), (0, 0, 0, 0))
    box = (x0 * k, y0 * k, (x1 + 1) * k, (y1 + 1) * k)
    centred(ImageDraw.Draw(over), box, text, fit_font(text, box[2] - box[0], box[3] - box[1]), (240, 240, 240, 255))
    im.alpha_composite(over.resize(im.size, Image.LANCZOS))
    return im


def pad(orig, dx):
    # The drawn controller keeps its shape and its lines (the title writes each function at the end of a line): the four
    # symbols, SELECT, START and the digits of the shoulder buttons are painted over with what an Xbox controller says.
    k = 4
    over = Image.new('RGBA', (orig.width * k, orig.height * k), (0, 0, 0, 0))
    dr = ImageDraw.Draw(over)
    white = (235, 235, 235, 255)

    def box(x0, y0, x1, y1):
        return ((x0 + dx) * k, y0 * k, (x1 + dx) * k, y1 * k)

    for x, y, letter, colour in ((428, 143, 'Y', Y), (383, 188, 'X', X), (473, 188, 'B', B), (428, 233, 'A', A)):
        dr.ellipse(box(x - 16, y - 16, x + 16, y + 16), fill=(38, 38, 38, 255))
        centred(dr, box(x - 16, y - 16, x + 16, y + 16), letter, fit_font(letter, 24 * k, 19 * k), colour + (255,))
    for x0, x1, text in ((205, 249, 'VIEW'), (301, 343, 'MENU')):
        dr.rectangle(box(x0, 162, x1, 177), fill=(2, 2, 2, 255))
        centred(dr, box(x0, 163, x1, 176), text, fit_font(text, 40 * k, 9 * k), white)
    for x, y, text in ((129, 24, 'LT'), (122, 58, 'LB'), (418, 24, 'RT'), (425, 58, 'RB')):
        dr.rounded_rectangle(box(x - 12, y - 8, x + 12, y + 8), 4 * k, fill=(34, 34, 34, 255))
        centred(dr, box(x - 12, y - 8, x + 12, y + 8), text, fit_font(text, 20 * k, 10 * k), white)
    im = orig.copy()
    im.alpha_composite(over.resize(orig.size, Image.LANCZOS))
    return im


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--archive', default=HDD_USRDIR + 'ms3patchv0106.psarc')
    ap.add_argument('--out', default=os.path.normpath(os.path.join(HERE, '..', 'port', 'pad_glyphs_xbox.bin')))
    ap.add_argument('--sheet', default='')
    a = ap.parse_args()
    arc = psarc_class()(a.archive)
    index = {n.lower(): i for i, n in enumerate(arc.names)}
    records, shots = [], []
    for pack in PACKS:
        d = arc.read(index[pack])
        names, ents = rpk_lib.parse_head(d)
        for e in ents:
            if e[0] != 5:
                continue
            nm = [names.get(o - 1, names.get(o, '?')) for o in e[4]][0]
            key = nm[:-4] if nm.endswith('.dds') else nm
            if key not in GLYPHS:
                continue
            o = e[3]
            w, h = struct.unpack_from('>HH', d, o + 0x1C)
            nb = ((w + 3) // 4) * ((h + 3) // 4) * 16
            data = d[o + 43:o + 43 + nb]
            if d[o + 0x23] != 0x0B or len(data) != nb or e[2] != 43 + nb:
                print(f'{key}: not a single-level DXT5 texture (format {d[o + 0x23]:#x}, {e[2]} bytes): skipped')
                continue
            orig = decode(w, h, data)
            kind = GLYPHS[key]
            new = face(w, h, kind[1], kind[2]) if kind[0] == 'face' else disc(orig, kind[1]) if kind[0] == 'disc' else pad(orig, kind[1]) if kind[0] == 'pad' else label(orig, kind[1])
            if new is None:
                print(f'{key}: no letters found: skipped')
                continue
            out = encode(new)
            assert len(out) == nb, (key, len(out), nb)
            records.append((w, h, nb, fnv64(data), out))
            shots.append((key, orig, decode(w, h, out)))
            print(f'{key:26s} {w:3d} x {h:3d}  {nb:5d} bytes  hash {fnv64(data):016X}')
    missing = sorted(set(GLYPHS) - {s[0] for s in shots})
    if missing:
        print('NOT FOUND:', ', '.join(missing))
    with open(a.out, 'wb') as f:
        f.write(b'PGLY1\0\0\0' + struct.pack('<I', len(records)))
        for w, h, nb, hv, out in records:
            f.write(struct.pack('<IIIQ', w, h, nb, hv) + out)
    print(f'{a.out}: {len(records)} textures')
    if a.sheet:
        cols = 6
        cw, ch = 300, 330
        sheet = Image.new('RGBA', (cols * cw, ((len(shots) + cols - 1) // cols) * ch), (70, 70, 70, 255))
        for i, (key, o, n) in enumerate(shots):
            x, y = (i % cols) * cw, (i // cols) * ch
            s = max(1, min(140 // o.height, 280 // o.width))
            sheet.alpha_composite(o.resize((o.width * s, o.height * s), Image.NEAREST), (x + 8, y + 4))
            sheet.alpha_composite(n.resize((n.width * s, n.height * s), Image.NEAREST), (x + 8, y + 156))
            ImageDraw.Draw(sheet).text((x + 8, y + 306), key, fill=(255, 255, 0, 255))
        sheet.convert('RGB').save(a.sheet)


if __name__ == '__main__':
    main()
