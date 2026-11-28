"""Decoder for SPGR sprite/picture containers (.25Z = 256 colours, .ENC = EGA).

Layout (all little endian, after LZSS decompression):
  +0   char[4] "SPGR"
  +4   u16     8          (bit planes of the 256 colour format?)
  +6   u16     0x14       (offset of the first image header)
  +8   u16     0
  +10  u32     size of the image data that follows the 16 byte header
  +14  u16     number of images
  +16  char[4] "DATA"
  then per image:
       u16 height, u16 width_in_bytes (width = 8 * width_in_bytes)
       height rows; each row stores `planes` bit planes one after another,
       width_in_bytes bytes per plane, MSB = leftmost pixel (Amiga style).

.25Z images have 8 planes. EGA .ENC images use 4 planes; single pictures
there have no SPGR header, just u16 height, u16 width_in_bytes.

usage: spgr.py <file> <out_prefix> [palette.bin]
"""
import struct
import sys


def planar_to_chunky(buf, w8, h, planes):
    w = w8 * 8
    out = bytearray(w * h)
    row_bytes = w8 * planes
    for y in range(h):
        row = buf[y * row_bytes:(y + 1) * row_bytes]
        for p in range(planes):
            bit = 1 << p
            pl = row[p * w8:(p + 1) * w8]
            for xb, v in enumerate(pl):
                if not v:
                    continue
                base = y * w + xb * 8
                for i in range(8):
                    if v & (0x80 >> i):
                        out[base + i] |= bit
    return w, h, bytes(out)


def read_images(d, planes=None):
    """Returns a list of (w, h, chunky_pixels)."""
    imgs = []
    if d[:4] == b'SPGR':
        planes = planes or 8
        n = struct.unpack_from('<H', d, 14)[0]
        p = 20
    else:
        planes = planes or 4
        n = 1
        p = 0
    for _ in range(n):
        h, w8 = struct.unpack_from('<HH', d, p)
        p += 4
        size = h * w8 * planes
        imgs.append(planar_to_chunky(d[p:p + size], w8, h, planes))
        p += size
    return imgs


def save_png(path, w, h, pix, pal):
    from PIL import Image
    im = Image.frombytes('P', (w, h), pix)
    im.putpalette(pal)
    im.save(path)


def vga_palette(raw):
    """6-bit VGA DAC triplets -> 8-bit RGB list."""
    return [min(255, v * 255 // 63) for v in raw[:768]] + [0] * (768 - len(raw[:768]))


if __name__ == '__main__':
    d = open(sys.argv[1], 'rb').read()
    pal = vga_palette(open(sys.argv[3], 'rb').read()) if len(sys.argv) > 3 else \
        [c for i in range(256) for c in (i, i, i)]
    for i, (w, h, pix) in enumerate(read_images(d)):
        save_png('%s_%02d.png' % (sys.argv[2], i), w, h, pix, pal)
