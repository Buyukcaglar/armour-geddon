"""Parses the Armour-Geddon world map (ARM_MAP.ENC) and renders it top-down to PNG.

Format: docs/formats/MAP.md. All words in the file are big-endian (Amiga order).
The object type tables the map refers to live in the game (DS:54DE, DS:F68E,
DS:D39A of the unpacked ARMOUR); the objects themselves are read from the
extracted .C25 files.

usage:
  mapview.py [MAP] [-o OUT.png] [--size PX] [--labels] [--dump]

MAP defaults to build/data/armour/ARM_MAP.ENC. The image has +x to the right and
+z up (seen from above; the game's y axis points down), one grid square per map
cell (0x80000 units, 4 km).
"""
import argparse
import os
import struct
import sys

from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import objview  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = os.path.join(ROOT, 'build', 'data', 'armour')
DEFAULT_MAP = os.path.join(DATA, 'ARM_MAP.ENC')

CELLS = 20
CELL = 0x80000                  # units per cell (19 bits)
WORLD = CELLS * CELL

# image segments (load segment 0) in the unpacked ARMOUR
DS = 0x2E15
NAME_SEG = 0x2D44               # object names (run-time 3544)
NAME_TABLE = 0x5A12             # DS: name pointers, FFFF ends (segments after loading)
TYPE_LIST = 0x54DE              # DS: one word per object type -77..55, 8000 ends
SPECIAL_TABLE = 0xF68E          # DS: 34-byte descriptors of map types 100..199
SURFACE_TABLE = 0xD39A          # DS: 4-byte descriptors of map types 200..


def be16(b, o):
    return struct.unpack_from('>H', b, o)[0]


def bes16(b, o):
    return struct.unpack_from('>h', b, o)[0]


def be32(b, o):
    return struct.unpack_from('>I', b, o)[0]


class Map:
    pass


def parse(b):
    m = Map()
    n = be16(b, 0)
    m.nodes = []
    p = 2
    rel = [bes16(b, p + 2 * i) for i in range(n)]
    p += 2 * n
    for i in range(n):
        x, z = struct.unpack_from('>ii', b, p + 8 * i)
        m.nodes.append((x, z))
    p += 8 * n
    m.links = []
    for i in range(n):
        a, c = be16(b, p + 4 * i), be16(b, p + 4 * i + 2)
        m.links.append((a // 8, c // 8))
        assert a == 8 * i and c == 8 * (i + rel[i]), 'link %d' % i
    p += 4 * n
    m.rel = rel
    # per cell: nodes (offsets * 8) and links (offsets * 4) to draw in that cell
    m.cell_net = []
    for c in range(CELLS * CELLS):
        if bes16(b, p) < 0:
            m.cell_net.append(([], []))
            p += 4
            continue
        lists = []
        for _ in range(2):
            items = []
            while True:
                v = bes16(b, p)
                p += 2
                if v < 0:
                    break
                items.append(v)
            lists.append(items)
        m.cell_net.append(([v // 8 for v in lists[0]], [v // 4 for v in lists[1]]))
    m.net_end = p
    table = p
    remap = table + 4 * CELLS * CELLS
    data = table + 8 * CELLS * CELLS
    m.cells = []
    for c in range(CELLS * CELLS):
        q = data + be16(b, table + 4 * c + 2)
        recs = []
        while not b[q] & 0x80:
            t = bes16(b, q)
            recs.append((t, be32(b, q + 2), be32(b, q + 6)))
            q += 10
        m.cells.append(recs)
    m.table = table
    m.remap_table = remap
    m.data = data
    # 1000:47B5: each map cell takes its statics (types 0..99) and ground surfaces
    # (200..) from a template cell; the cell lists are rewritten in place, in order
    m.src_static = list(range(CELLS * CELLS))
    m.src_surface = list(range(CELLS * CELLS))
    for c in range(CELLS * CELLS):
        m.src_static[c] = m.src_static[be16(b, remap + 4 * c)]
        m.src_surface[c] = m.src_surface[be16(b, remap + 4 * c + 2)]
    return m


class Game:
    """Object type tables read from the unpacked game."""

    def __init__(self, exe):
        d = open(exe, 'rb').read()
        self.img = d[struct.unpack_from('<H', d, 8)[0] * 16:]
        self.names = []
        p = NAME_TABLE
        while self.w(DS, p) != 0xFFFF:
            self.names.append(self.cstr(NAME_SEG, self.w(DS, p)))
            p += 2
        self.types = {}
        p, k = TYPE_LIST, 0
        while self.w(DS, p) != 0x8000:
            v = self.s(DS, p)
            self.types[k - 77] = self.names[(-v if v < 0 else v) - 1]
            p += 2
            k += 1
        self.cache = {}

    def w(self, seg, off):
        return struct.unpack_from('<H', self.img, seg * 16 + off)[0]

    def s(self, seg, off):
        return struct.unpack_from('<h', self.img, seg * 16 + off)[0]

    def cstr(self, seg, off):
        b = self.img[seg * 16 + off:seg * 16 + off + 16]
        return b.split(b'\0')[0].decode('latin1')

    def special(self, t):
        """Map type 100..199 -> (object type, raw 34-byte descriptor)."""
        a = SPECIAL_TABLE + (t - 100) * 34
        return self.s(DS, a), self.img[DS * 16 + a:DS * 16 + a + 34]

    def surface(self, t):
        """Map type 200.. -> (surface class, object type)."""
        a = SURFACE_TABLE + 4 * (t - 200)
        return self.w(DS, a), self.w(DS, a + 2) + 0x19

    def obj(self, objtype):
        name = self.types.get(objtype)
        if name is None:
            return None, '?%d' % objtype
        if name not in self.cache:
            path = os.path.join(DATA, name.upper() + '.C25')
            self.cache[name] = objview.parse(open(path, 'rb').read()) if os.path.exists(path) else None
        return self.cache[name], name


def resolve(game, t):
    """Map record type -> (class, object type)."""
    if t < 100:
        return 'static', t
    if t < 200:
        return 'special', game.special(t)[0]
    return 'surface', game.surface(t)[1]


def draw_obj(drw, obj, x, z, tf, vga, outline=None):
    """Draws an object from above (list 7: camera above, -x, -z side)."""
    vl, fl, _ = obj.lists[7]
    for fo in fl:
        f = obj.faces[fo]
        pts = [tf(x + obj.verts[k][0], z + obj.verts[k][2]) for k in f.verts]
        if f.n == 0:
            continue
        if f.n == 1:
            c = objview.vga_colour(f.col_front)
            if c is not None:
                drw.line(pts[:2], fill=vga[c])
            continue
        (x0, y0), (x1, y1), (x2, y2) = pts[0], pts[1], pts[2]
        cr = (x1 - x0) * (y2 - y1) - (x2 - x1) * (y1 - y0)
        c = objview.vga_colour(f.col_front if cr >= 0 else f.col_back)
        if c is None:
            continue
        drw.polygon(pts[:-1], fill=vga[c], outline=outline)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('map', nargs='?', default=DEFAULT_MAP)
    ap.add_argument('-o', '--out', default='arm_map.png')
    ap.add_argument('--size', type=int, default=2000)
    ap.add_argument('--labels', action='store_true', help='name the targets (types 100..199)')
    ap.add_argument('--dump', action='store_true', help='print every record')
    ap.add_argument('--exe', default=objview.DEFAULT_EXE)
    a = ap.parse_args()
    b = open(a.map, 'rb').read()
    m = parse(b)
    game = Game(a.exe)
    vga, _ = objview.load_palettes(a.exe)

    if a.dump:
        print('%d network nodes' % len(m.nodes))
        for i, ((x, z), (f, t)) in enumerate(zip(m.nodes, m.links)):
            print('  node %2d  x %08X z %08X  link -> %d' % (i, x, z, t))
        print('cell table at %X, template table at %X, records at %X, file %X' % (
            m.table, m.remap_table, m.data, len(b)))
        for c, recs in enumerate(m.cells):
            if not recs and not m.cell_net[c][0] and m.src_static[c] == c and m.src_surface[c] == c:
                continue
            print('cell %3d (x %2d, z %2d): statics from %d, surfaces from %d, nodes %s links %s' % (
                c, c // CELLS, c % CELLS, m.src_static[c], m.src_surface[c],
                m.cell_net[c][0], m.cell_net[c][1]))
            for t, x, z in recs:
                cls, ot = resolve(game, t)
                _, name = game.obj(ot)
                print('    %3d %-7s %-9s x %06X z %06X' % (t, cls, name, x, z))

    S = a.size
    k = S / WORLD

    def tf(x, z):
        return (x * k, S - z * k)

    img = Image.new('RGB', (S, S), (70, 92, 52))
    drw = ImageDraw.Draw(img)
    for i in range(CELLS + 1):
        g = i * CELL * k
        drw.line([(g, 0), (g, S)], fill=(84, 108, 64))
        drw.line([(0, g), (S, g)], fill=(84, 108, 64))
    for c in range(CELLS * CELLS):
        cx, cz = c // CELLS, c % CELLS
        x0, y0 = tf(cx * CELL, (cz + 1) * CELL)
        drw.text((x0 + 2, y0 + 1), str(c), fill=(110, 135, 90))
    # surfaces first (roads, water, runways), then statics, then targets
    order = {'surface': 0, 'static': 1, 'special': 2}
    items = []
    for c, recs in enumerate(m.cells):
        ox, oz = (c // CELLS) * CELL, (c % CELLS) * CELL
        # targets: absolute coordinates, from the cell's own record list
        for t, x, z in recs:
            cls, ot = resolve(game, t)
            if cls == 'special':
                items.append((order[cls], cls, t, ot, x, z))
        # statics and surfaces: template cells, coordinates relative to the cell
        # (the game masks them to 19 bits)
        for src, want in ((m.src_static[c], 'static'), (m.src_surface[c], 'surface')):
            for t, x, z in m.cells[src]:
                cls, ot = resolve(game, t)
                if cls == want:
                    items.append((order[cls], cls, t, ot, ox + (x & 0x7FFFF), oz + (z & 0x7FFFF)))
    items.sort(key=lambda i: i[0])
    for _, cls, t, ot, x, z in items:
        obj, name = game.obj(ot)
        if obj is not None:
            draw_obj(drw, obj, x, z, tf, vga, outline=(0, 0, 0) if cls == 'special' else None)
        if cls == 'special':
            px, py = tf(x, z)
            drw.ellipse([px - 2, py - 2, px + 2, py + 2], outline=(255, 60, 60))
            if a.labels:
                drw.text((px + 3, py - 5), name, fill=(255, 220, 220))
    # power network: cables between nodes (drawn in 3D as yellow lines, colour DS:BED6)
    for i, j in m.links:
        if i != j:
            drw.line([tf(*m.nodes[i]), tf(*m.nodes[j])], fill=(255, 255, 0), width=2)
    for x, z in m.nodes:
        px, py = tf(x, z)
        drw.ellipse([px - 3, py - 3, px + 3, py + 3], outline=(255, 255, 0))
    img.save(a.out)
    print('wrote %s' % a.out)


if __name__ == '__main__':
    main()
