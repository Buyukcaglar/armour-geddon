"""Lister/extractor for the Shadow Software archive appended to ARMOUR (and FILM).

Format, reverse engineered from the game's virtual file open routine
(ARMOUR seg 0FDF:04D9 in the unpacked image):

  The archive starts right after the MZ image (the loader computes
  (pages-1)*512 + last_page_bytes from the MZ header) or at file offset 0
  when the file is not an MZ executable.

  header, 12 bytes:
    u16  count        number of directory entries (< 800)
    u16  key          XOR key: low byte = start value, high byte = increment
    char sig[6]       "SHADOW"
    u16  entry_size   size of one directory entry (26)

  directory, count * entry_size bytes, encrypted as one continuous stream:
    for each byte: b ^= key_lo; key_lo += key_hi   (8-bit arithmetic)

  directory entry (26 bytes, decrypted):
    +0x00  u8[5]  unknown (flags/type?)
    +0x05  u32    data offset, relative to the archive start
    +0x09  u32    data size (the loader returns it as CX=low word? see notes)
    +0x0D  char[] file name, upper case, NUL terminated (max 13 bytes)

Every member is LZSS compressed (see lzss.py); members are written
decompressed unless --raw is given.

usage: shadow_archive.py <file> [outdir] [--raw]
"""
import os
import struct
import sys

from lzss import decompress


def archive_start(d):
    if d[:2] == b'MZ':
        last, pages = struct.unpack_from('<HH', d, 2)
        return (pages - 1) * 512 + last
    return 0


def read_dir(d):
    base = archive_start(d)
    count, key, sig, esize = struct.unpack_from('<HH6sH', d, base)
    if sig != b'SHADOW':
        raise ValueError('no SHADOW archive at 0x%x' % base)
    k_lo, k_hi = key & 0xFF, key >> 8
    raw = bytearray(d[base + 12:base + 12 + count * esize])
    for i in range(len(raw)):
        raw[i] ^= k_lo
        k_lo = (k_lo + k_hi) & 0xFF
    entries = []
    for i in range(count):
        e = raw[i * esize:(i + 1) * esize]
        unk = e[0:5]
        off, size = struct.unpack_from('<II', e, 5)
        name = e[13:].split(b'\0')[0].decode('latin1')
        entries.append(dict(name=name, offset=off, size=size, unk=unk.hex()))
    return base, entries


def main():
    d = open(sys.argv[1], 'rb').read()
    base, entries = read_dir(d)
    print('archive at 0x%x, %d entries' % (base, len(entries)))
    for e in entries:
        print('  %-14s off %8x size %8d  unk %s' % (e['name'], e['offset'], e['size'], e['unk']))
    if len(sys.argv) > 2:
        os.makedirs(sys.argv[2], exist_ok=True)
        for e in entries:
            data = d[base + e['offset']:base + e['offset'] + e['size']]
            if '--raw' not in sys.argv:
                data = decompress(data)[0]
            with open(os.path.join(sys.argv[2], e['name']), 'wb') as f:
                f.write(data)


if __name__ == '__main__':
    main()
