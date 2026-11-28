"""Parses Armour-Geddon 3D objects (.C25 VGA / .C16 EGA) and renders them to PNG.

Format: docs/formats/OBJECTS.md. Faces are drawn the way the game does it: in the
order of one of the eight draw-order lists (painter's algorithm, no depth sort),
with the front colour if the projected polygon is clockwise on screen (y down)
and the back colour otherwise (1000:74DD); a colour that converts to FFFF is not
drawn. One-vertex faces are dots, two-vertex faces are lines (1000:803F).

usage:
  objview.py FILE [-o OUT.png] [--list N | --sheet] [--size PX] [--wire] [--info]
  objview.py --check DIR          parse every .C25/.C16 in DIR and check invariants
  objview.py --gallery DIR -o OUT.png [--ext C25|C16]   one tile per object

FILE is a decompressed archive member (build/data/armour/*.C25). The palettes are
read from the unpacked game (build/unpacked/dosbox/ARMOUR, --exe to change).
"""
import argparse
import glob
import math
import os
import struct
import sys

from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_EXE = os.path.join(ROOT, 'build', 'unpacked', 'dosbox', 'ARMOUR')

# Image segments (load segment 0) of data in the unpacked ARMOUR.
VGA_PALETTE = (0x2C65, 0x0662)        # 768 bytes, 6-bit DAC values
# The EGA 3D view's 16 colours depend on the mission: 1000:5325 picks them from the
# tables DS:3D84 / DS:3DB6 by mission number (the cockpit loads them at the top of each
# frame; DS:A295 is the panel's and the menus' set). DS:A512 is the daytime set of most
# missions.
EGA_PALETTE = (0x2E15, 0xA512)        # 48 bytes, 16 colours


def u16(b, o):
    return struct.unpack_from('<H', b, o)[0]


def s16(b, o):
    return struct.unpack_from('<h', b, o)[0]


def u32(b, o):
    return struct.unpack_from('<I', b, o)[0]


class Face:
    def __init__(self, off, n, col_front, col_back, verts):
        self.off = off            # byte offset in the file
        self.n = n                # count word: vertices - 1 (0 dot, 1 line, >= 2 polygon)
        self.col_front = col_front
        self.col_back = col_back
        self.verts = verts        # vertex indices, n + 2 of them (closed: first repeated)


class Obj:
    pass


def parse(data):
    """Parses an object file; returns an Obj (raises ValueError if malformed)."""
    o = Obj()
    o.data = data
    o.list_offs = [u16(data, 2 * i) for i in range(8)]
    o.vt = u16(data, 0x10)
    o.nverts = u16(data, 0x12) + 1
    o.flags = data[0x14]
    o.flags2 = data[0x15]
    o.wide = not (o.flags & 0x80)             # 32-bit vertices (12-byte entries)
    o.has_slices = bool(o.flags & 0x40)
    o.radius = u32(data, 0x16)
    o.box = u32(data, 0x1A)
    o.range = u32(data, 0x1E)
    o.height = u32(data, 0x22)
    o.dot_colour = u16(data, 0x26)
    o.runtime = data[0x28:0x2E]
    o.slices = []
    o.slice_shift = None
    if o.has_slices:
        o.slice_shift = u16(data, 0x2E)
        for p in range(0x30, o.vt, 16):
            o.slices.append(struct.unpack_from('<4i', data, p))
    vs = 12 if o.wide else 6
    fmt = '<3i' if o.wide else '<3h'
    o.verts = [struct.unpack_from(fmt, data, o.vt + i * vs) for i in range(o.nverts)]
    # faces: from the end of the vertex table up to the first list
    o.faces = {}
    p = o.vt + o.nverts * vs
    end = min(o.list_offs)
    while p < end:
        n = u16(data, p)
        cnt = n & 0x3FFF
        refs = [u16(data, p + 6 + 2 * k) for k in range(cnt + 2)]
        for r in refs:
            if r % 6 or r // 6 >= o.nverts:
                raise ValueError('face at %X: bad vertex offset %X' % (p, r))
        o.faces[p] = Face(p, n, u16(data, p + 2), u16(data, p + 4), [r // 6 for r in refs])
        p += 6 + 2 * (cnt + 2)
    if p != end:
        raise ValueError('face area ends at %X, first list at %X' % (p, end))
    # lists: vertex offsets (>= 0), then self-relative face references (< 0); the
    # first word >= 0 after them ends the list (1000:65A7). That is usually 0000, but
    # a list may also run straight into the next list, whose first vertex ends it.
    o.lists = []
    o.unterminated = []
    for i, lo in enumerate(o.list_offs):
        p = lo
        vl = []
        while True:
            v = s16(data, p)
            if v < 0:
                break
            if v % 6 or v // 6 >= o.nverts:
                raise ValueError('list at %X: bad vertex offset %X' % (lo, v))
            vl.append(v // 6)
            p += 2
        fl = []
        while True:
            v = s16(data, p)
            if v >= 0:
                if v:
                    o.unterminated.append(i)
                break
            p += 2
            f = p + v                 # relative to the word after the reference
            if f not in o.faces:
                raise ValueError('list at %X: reference to %X is not a face' % (lo, f))
            fl.append(f)
        o.lists.append((vl, fl, p))
    # the loader (23AA:0886) keeps the file up to the first 0000 that follows the
    # first negative word of list 7
    p = o.list_offs[7]
    while s16(data, p) >= 0:
        p += 2
    p += 2
    while u16(data, p):
        p += 2
    o.size = p + 2
    return o


def vga_colour(word):
    """23AA:0485, VGA ([196E] = 1): high byte 0 = not drawn, else the low byte."""
    if word >> 8 == 0:
        return None
    return word & 0xFF


def ega_colour(word):
    """23AA:0485, EGA: returns the dither byte (two EGA colours) or None (FFFF)."""
    if word & 0xC003 == 0:
        return None
    k = word & 0x1C
    if k == 0:
        c = (word & 0x3C00) >> 10
        return c << 4 | c
    if k == 4:
        return (word & 0x1FE0) >> 5
    return None


def load_palettes(exe, ega_offset=None):
    vga = [(i, i, i) for i in range(256)]
    ega = [((i & 4) * 42, (i & 2) * 85, (i & 1) * 170) for i in range(16)]
    try:
        d = open(exe, 'rb').read()
        hdr = u16(d, 8) * 16
        p = hdr + VGA_PALETTE[0] * 16 + VGA_PALETTE[1]
        vga = [tuple(min(255, x * 255 // 63) for x in d[p + 3 * i:p + 3 * i + 3]) for i in range(256)]
        p = hdr + EGA_PALETTE[0] * 16 + (ega_offset if ega_offset is not None else EGA_PALETTE[1])
        ega = [tuple(min(255, x * 255 // 63) for x in d[p + 3 * i:p + 3 * i + 3]) for i in range(16)]
    except OSError:
        print('warning: %s not found, using placeholder palettes' % exe, file=sys.stderr)
    return vga, ega


class Painter:
    """Fills with a VGA palette index or an EGA dither byte (checkerboard, 1000:7BD2)."""

    def __init__(self, ega, vga_pal, ega_pal):
        self.ega = ega
        self.vga_pal = vga_pal
        self.ega_pal = ega_pal
        self.tiles = {}

    def convert(self, word):
        return ega_colour(word) if self.ega else vga_colour(word)

    def fill(self, img, pts, c, scale):
        if not self.ega:
            ImageDraw.Draw(img).polygon(pts, fill=self.vga_pal[c], outline=self.vga_pal[c])
            return
        lo, hi = self.ega_pal[c & 15], self.ega_pal[c >> 4]
        if lo == hi:
            ImageDraw.Draw(img).polygon(pts, fill=lo, outline=lo)
            return
        mask = Image.new('L', img.size, 0)
        ImageDraw.Draw(mask).polygon(pts, fill=255, outline=255)
        key = (c, img.size, scale)
        if key not in self.tiles:
            # leftmost pixel of a byte is the low nibble, rows alternate (one bit rotation)
            t = Image.new('RGB', img.size)
            px = t.load()
            for y in range(img.size[1]):
                for x in range(img.size[0]):
                    px[x, y] = lo if ((x // scale) + (y // scale)) % 2 == 0 else hi
            self.tiles[key] = t
        img.paste(self.tiles[key], (0, 0), mask)

    def line(self, img, pts, c, width):
        col = self.vga_pal[c] if not self.ega else self.ega_pal[c & 15]
        ImageDraw.Draw(img).line(pts, fill=col, width=width)


def camera_for_list(i):
    """Camera direction for list i: bit 2 (x), bit 1 (y), bit 0 (z) set when the
    object lies on the positive side of the camera (5AAB..5AF9: bp = 8, 4, 2)."""
    sx = 1 if i & 4 else -1
    sy = 1 if i & 2 else -1
    sz = 1 if i & 1 else -1
    return (-sx * 1.0, -sy * 0.55, -sz * 0.8)   # camera position, object at the origin


def norm(v):
    m = math.sqrt(sum(x * x for x in v)) or 1.0
    return tuple(x / m for x in v)


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def render(obj, list_index, painter, size=320, wire=False, scale=2, cam=None):
    """Renders the object as the game would with draw-order list list_index.
    Camera space follows the game: x right, y down, z forward."""
    W = H = size
    img = Image.new('RGB', (W, H), (40, 40, 48))
    if cam is None:
        cam = camera_for_list(list_index)
    r = max(1.0, max(math.sqrt(x * x + y * y + z * z) for x, y, z in obj.verts))
    camdir = norm(cam)
    cpos = tuple(c * r * 3.2 for c in camdir)
    f = norm(tuple(-c for c in cpos))
    down = (0.0, 1.0, 0.0)
    if abs(dot(f, down)) > 0.999:
        down = (0.0, 0.0, 1.0)
    right = norm(cross(down, f))
    d = cross(f, right)
    focal = W * 1.15
    proj = []
    for v in obj.verts:
        p = tuple(a - b for a, b in zip(v, cpos))
        z = dot(p, f)
        z = max(z, 1e-3)
        proj.append((W / 2 + focal * dot(p, right) / z, H / 2 + focal * dot(p, d) / z))
    vl, fl, _ = obj.lists[list_index]
    for fo in fl:
        face = obj.faces[fo]
        pts = [proj[k] for k in face.verts]
        if face.n == 0:
            c = painter.convert(face.col_front)
            if c is not None:
                x, y = pts[0]
                ImageDraw.Draw(img).rectangle([x - scale, y - scale, x + scale, y + scale],
                                              fill=painter.vga_pal[c] if not painter.ega else painter.ega_pal[c & 15])
            continue
        if face.n == 1:
            c = painter.convert(face.col_front)
            if c is not None:
                painter.line(img, pts[:2], c, max(1, scale))
            continue
        # back-face test of 1000:74DD on the first three points
        (x0, y0), (x1, y1), (x2, y2) = pts[0], pts[1], pts[2]
        cr = (x1 - x0) * (y2 - y1) - (x2 - x1) * (y1 - y0)
        word = face.col_front if cr >= 0 else face.col_back
        c = painter.convert(word)
        if c is not None:
            painter.fill(img, pts[:-1], c, scale)
    if wire:
        drw = ImageDraw.Draw(img)
        for fo in fl:
            pts = [proj[k] for k in obj.faces[fo].verts]
            if len(pts) > 1:
                drw.line(pts, fill=(255, 255, 255), width=1)
    return img


def info(obj, name=''):
    print('%s: %d vertices (%s), %d faces, flags %02X %02X' % (
        name, obj.nverts, '32-bit' if obj.wide else '16-bit', len(obj.faces), obj.flags, obj.flags2))
    print('  radius %d  box %d  range %d  height %d  dot colour %04X  runtime %s' % (
        obj.radius, obj.box, obj.range, obj.height, obj.dot_colour, obj.runtime.hex()))
    if obj.has_slices:
        print('  slices: shift %d (height %d each), %d slices' % (
            obj.slice_shift, 16 << obj.slice_shift, len(obj.slices)))
        for k, s in enumerate(obj.slices):
            print('    %2d  x %d..%d  z %d..%d' % (k, *s))
    for i, (vl, fl, _) in enumerate(obj.lists):
        print('  list %d @%04X: %d vertices, faces %s' % (
            i, obj.list_offs[i], len(vl), ' '.join('%X' % f for f in fl)))
    for fo, f in sorted(obj.faces.items()):
        print('  face %04X n=%d front %04X back %04X verts %s' % (
            fo, f.n, f.col_front, f.col_back, f.verts))


def check(directory):
    bad = 0
    files = sorted(glob.glob(os.path.join(directory, '*.C25')) + glob.glob(os.path.join(directory, '*.C16')))
    for path in files:
        name = os.path.basename(path)
        data = open(path, 'rb').read()
        try:
            o = parse(data)
        except ValueError as e:
            print('%s: %s' % (name, e))
            bad += 1
            continue
        problems = []
        if o.size != len(data):
            problems.append('size %d, file %d' % (o.size, len(data)))
        if o.has_slices != (o.vt != 0x2E):
            problems.append('bit 6 / vertex table offset')
        if o.has_slices and len(o.slices) != -(-o.height // (16 << o.slice_shift)):
            problems.append('%d slices for height %d' % (len(o.slices), o.height))
        if o.runtime != b'\xff' * 6:
            problems.append('+28 not FFFF')
        rr = max(math.sqrt(x * x + y * y + z * z) for x, y, z in o.verts)
        if abs(rr - o.radius) > 2:
            problems.append('radius %d, vertices %.1f' % (o.radius, rr))
        ys = [v[1] for v in o.verts]
        if abs((max(ys) - min(ys)) - o.height) > 2:
            problems.append('height %d, y extent %d' % (o.height, max(ys) - min(ys)))
        used = set()
        for i, (vl, fl, _) in enumerate(o.lists):
            vs = set(vl)
            used.update(fl)
            for fo in fl:
                if not set(o.faces[fo].verts) <= vs:
                    problems.append('list %d uses an untransformed vertex' % i)
                    break
            if len(fl) != len(set(fl)):
                problems.append('list %d repeats a face' % i)
        if used != set(o.faces):
            problems.append('%d faces in no list' % len(set(o.faces) - used))
        for f in o.faces.values():
            if f.verts[0] != f.verts[-1]:
                problems.append('face %X not closed' % f.off)
                break
            if f.n >> 14:
                problems.append('face %X count flags %X' % (f.off, f.n >> 14))
                break
        if problems:
            bad += 1
            print('%s: %s' % (name, '; '.join(problems)))
    print('%d files, %d with findings' % (len(files), bad))
    return bad


def gallery(directory, out, ext, painter_args, tile=160):
    files = sorted(glob.glob(os.path.join(directory, '*.' + ext)))
    cols = 12
    rows = -(-len(files) // cols)
    sheet = Image.new('RGB', (cols * tile, rows * (tile + 12)), (20, 20, 24))
    drw = ImageDraw.Draw(sheet)
    painter = Painter(ext.upper() == 'C16', *painter_args)
    for k, path in enumerate(files):
        o = parse(open(path, 'rb').read())
        im = render(o, 7, painter, size=tile, scale=1)
        x, y = (k % cols) * tile, (k // cols) * (tile + 12)
        sheet.paste(im, (x, y))
        drw.text((x + 2, y + tile), os.path.basename(path)[:-4], fill=(220, 220, 220))
    sheet.save(out)
    print('wrote %s (%d objects)' % (out, len(files)))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('file', nargs='?')
    ap.add_argument('-o', '--out')
    ap.add_argument('--list', type=int, default=7, help='draw-order list 0..7 (default 7)')
    ap.add_argument('--sheet', action='store_true', help='all eight lists side by side')
    ap.add_argument('--size', type=int, default=320)
    ap.add_argument('--wire', action='store_true', help='overlay the edges')
    ap.add_argument('--info', action='store_true', help='print the parsed structure')
    ap.add_argument('--check', metavar='DIR')
    ap.add_argument('--gallery', metavar='DIR')
    ap.add_argument('--ext', default='C25')
    ap.add_argument('--exe', default=DEFAULT_EXE)
    ap.add_argument('--ega-palette', type=lambda x: int(x, 16), default=None,
                    help='DS offset (hex) of the 16-colour set for EGA renders (default A512)')
    a = ap.parse_args()
    if a.check:
        sys.exit(1 if check(a.check) else 0)
    vga_pal, ega_pal = load_palettes(a.exe, a.ega_palette)
    if a.gallery:
        gallery(a.gallery, a.out or 'gallery.png', a.ext, (vga_pal, ega_pal))
        return
    if not a.file:
        ap.error('FILE is required')
    obj = parse(open(a.file, 'rb').read())
    name = os.path.basename(a.file)
    if a.info:
        info(obj, name)
    painter = Painter(name.upper().endswith('.C16'), vga_pal, ega_pal)
    out = a.out or os.path.splitext(name)[0] + '.png'
    if a.sheet:
        tiles = [render(obj, i, painter, a.size, a.wire) for i in range(8)]
        sheet = Image.new('RGB', (4 * a.size, 2 * a.size))
        for i, t in enumerate(tiles):
            ImageDraw.Draw(t).text((4, 4), 'list %d' % i, fill=(255, 255, 0))
            sheet.paste(t, ((i % 4) * a.size, (i // 4) * a.size))
        sheet.save(out)
    else:
        render(obj, a.list, painter, a.size, a.wire).save(out)
    print('wrote %s' % out)


if __name__ == '__main__':
    main()
