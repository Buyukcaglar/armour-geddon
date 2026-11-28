"""Decodes the films (.ENZ) of FILM into PNG frames and/or a contact sheet.

An .ENZ member of FILM's SHADOW archive is an Autodesk Animator FLI file
(magic 0xAF11, 320x200, 256 colours) compressed with LZHUF (tools/lzhuf.py).
See docs/formats/FILM.md.

usage:
  enzview.py <film.enz | NAME.ENZ> [outdir] [--frames] [--sheet] [--all] [--raw]

  The input is an .ENZ file as stored in the archive (LZHUF, the default), or an
  already decompressed FLI (--raw). A bare member name (01.ENZ ... FAIL.ENZ) is
  read straight from build/unpacked/dosbox/FILM's archive.
  --frames   write every displayed frame as outdir/<name>_NNN.png
  --sheet    write outdir/<name>_sheet.png (default when neither is given)
  --all      decode every frame of the file, including the two last frames and
             the FLI ring frame that FILM never shows (see FILM.md, "Playback")
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

import lzhuf  # noqa: E402

W, H = 320, 200
FLI_COLOR, FLI_LC, FLI_BLACK, FLI_BRUN, FLI_COPY = 11, 12, 13, 15, 16


def load(arg, raw=False):
    if not os.path.exists(arg):
        import shadow_archive
        d = open(os.path.join(ROOT, 'build', 'unpacked', 'dosbox', 'FILM'), 'rb').read()
        base, entries = shadow_archive.read_dir(d)
        for e in entries:
            if e['name'].upper() == arg.upper():
                return lzhuf.decompress(d[base + e['offset']:base + e['offset'] + e['size']])
        raise SystemExit('no file or FILM member %s' % arg)
    data = open(arg, 'rb').read()
    if raw or data[4:6] == b'\x11\xaf':
        return data
    fli = lzhuf.decompress(data)
    if fli[4:6] != b'\x11\xaf':
        raise SystemExit('%s: not an LZHUF-packed FLI (build/data/film/*.ENZ from extract_all.py '
                         'went through the wrong decoder; pass the member name, e.g. 01.ENZ)' % arg)
    return fli


def header(fli):
    size, magic, frames, w, h, depth, flags, speed = struct.unpack_from('<IHHHHHHH', fli, 0)
    if magic != 0xAF11 or (w, h) != (W, H):
        raise ValueError('not a 320x200 FLI (magic %04X)' % magic)
    return dict(size=size, frames=frames, depth=depth, flags=flags, speed=speed)


def frames(fli):
    """Yields (index, frame bytes offset, [(chunk type, chunk data)]) for every frame
    record, ring frame included."""
    p, n = 0x80, 0
    while p + 16 <= len(fli):
        fsize, fmagic, nchunks = struct.unpack_from('<IHH', fli, p)
        if fmagic != 0xF1FA:
            raise ValueError('bad frame magic %04X at %X' % (fmagic, p))
        q, chunks = p + 16, []
        for _ in range(nchunks):
            csize, ctype = struct.unpack_from('<IH', fli, q)
            chunks.append((ctype, fli[q + 6:q + csize]))
            q += csize
        yield n, p, chunks
        p += fsize
        n += 1


def apply_color(data, pal):
    """FLI_COLOR (11): u16 packets; per packet u8 skip, u8 count (0 = 256), count RGB
    triplets of 6-bit VGA DAC values."""
    npk = struct.unpack_from('<H', data, 0)[0]
    p, idx = 2, 0
    for _ in range(npk):
        idx += data[p]
        cnt = data[p + 1] or 256
        p += 2
        for i in range(cnt):
            pal[idx + i] = tuple(data[p + 3 * i:p + 3 * i + 3])
        p += 3 * cnt
        idx += cnt


def apply_brun(data, screen):
    """FLI_BRUN (15), as FILM 0800:01CD decodes it: per line u8 packet count, per packet
    s8 n: n >= 0 fill n pixels with the next byte, n < 0 copy -n bytes. FILM writes the
    pixels sequentially from A000:0000 until 64000 have been written."""
    p, o = 0, 0
    while o < W * H and p < len(data):
        npk = data[p]
        p += 1
        for _ in range(npk):
            n = data[p]
            p += 1
            if n >= 0x80:
                n = 0x100 - n
                screen[o:o + n] = data[p:p + n]
                p += n
            else:
                screen[o:o + n] = bytes([data[p]]) * n
                p += 1
            o += n


def apply_lc(data, screen):
    """FLI_LC (12), as FILM 0800:02CD decodes it: u16 lines to skip, u16 line count (FILM
    ignores it and stops at the end of the chunk or line 200); per line u8 packet count;
    per packet u8 x skip, s8 n: n > 0 copy n bytes, n < 0 fill -n pixels with the next byte."""
    y = struct.unpack_from('<H', data, 0)[0]
    nlines = struct.unpack_from('<H', data, 2)[0]
    p = 4
    for _ in range(nlines):
        if y >= H or p >= len(data):
            break
        npk = data[p]
        p += 1
        x = 0
        for _ in range(npk):
            x += data[p]
            n = data[p + 1]
            p += 2
            o = y * W + x
            if n >= 0x80:
                n = 0x100 - n
                screen[o:o + n] = bytes([data[p]]) * n
                p += 1
            else:
                screen[o:o + n] = data[p:p + n]
                p += n
            x += n
        y += 1


def decode(fli, all_frames=False):
    """Yields (frame index, palette, screen bytes) for each frame FILM displays
    (frames 0 .. N-3), or for every record with all_frames."""
    hdr = header(fli)
    last = hdr['frames'] - 3 if not all_frames else 1 << 30
    pal = [(0, 0, 0)] * 256
    screen = bytearray(W * H)
    for n, _, chunks in frames(fli):
        if n > last:
            break
        for ctype, data in chunks:
            if ctype == FLI_COLOR:
                apply_color(data, pal)
            elif ctype == FLI_BRUN:
                apply_brun(data, screen)
            elif ctype == FLI_LC:
                apply_lc(data, screen)
            elif ctype == FLI_BLACK:
                screen[:] = bytes(W * H)
            elif ctype == FLI_COPY:
                screen[:] = data[:W * H]
            else:
                raise ValueError('frame %d: chunk type %d' % (n, ctype))
        yield n, list(pal), bytes(screen)


def to_image(pal, screen):
    from PIL import Image
    im = Image.frombytes('P', (W, H), screen)
    flat = []
    for r, g, b in pal:
        flat += [(r << 2) | (r >> 4), (g << 2) | (g >> 4), (b << 2) | (b >> 4)]
    im.putpalette(flat)
    return im.convert('RGB')


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    opts = {a for a in sys.argv[1:] if a.startswith('--')}
    if not args:
        raise SystemExit(__doc__)
    name = os.path.splitext(os.path.basename(args[0]))[0].lower()
    out = args[1] if len(args) > 1 else '.'
    os.makedirs(out, exist_ok=True)
    fli = load(args[0], '--raw' in opts)
    hdr = header(fli)
    print('%s: %d frames (+ring), speed %d, flags %d, %d bytes' % (name, hdr['frames'], hdr['speed'],
                                                                   hdr['flags'], hdr['size']))
    want_frames = '--frames' in opts
    want_sheet = '--sheet' in opts or not want_frames
    thumbs = []
    for n, pal, screen in decode(fli, '--all' in opts):
        im = to_image(pal, screen)
        if want_frames:
            im.save(os.path.join(out, '%s_%03d.png' % (name, n)))
        if want_sheet:
            thumbs.append(im.resize((W // 2, H // 2)))
    if want_sheet and thumbs:
        from PIL import Image
        cols = 8
        rows = (len(thumbs) + cols - 1) // cols
        sheet = Image.new('RGB', (cols * W // 2, rows * H // 2))
        for i, t in enumerate(thumbs):
            sheet.paste(t, ((i % cols) * W // 2, (i // cols) * H // 2))
        path = os.path.join(out, '%s_sheet.png' % name)
        sheet.save(path)
        print('wrote', path)
    print('%d frames shown' % len(thumbs) if thumbs else '')


if __name__ == '__main__':
    main()
