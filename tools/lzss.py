"""Shadow Software LZSS decompressor (ARMOUR 23AA:7EEC).

Okumura-style LZSS:
  * 4096 byte ring buffer, zero filled, write position starts at 0xFEE
  * flag byte, bits consumed LSB first; 1 = literal byte, 0 = reference
  * reference = 2 bytes b1 b2: position = b1 | (b2 & 0xF0) << 4,
    length = (b2 & 0x0F) + 3
  * the reference 00 00 followed by a 00 byte terminates the stream; any
    other byte after 00 00 is pushed back and 00 00 is a normal reference.

decompress() returns (data, bytes_consumed).
"""
import sys


def decompress(src, pos=0):
    ring = bytearray(4096)
    r = 0xFEE
    out = bytearray()
    n = len(src)
    flags = 0
    while pos < n:
        flags >>= 1
        if not flags & 0x100:
            flags = src[pos] | 0xFF00
            pos += 1
            if pos >= n:
                break
        if flags & 1:
            c = src[pos]
            pos += 1
            out.append(c)
            ring[r] = c
            r = (r + 1) & 0xFFF
            continue
        if pos + 1 >= n:
            break
        b1, b2 = src[pos], src[pos + 1]
        pos += 2
        if b1 == 0 and b2 == 0 and (pos >= n or src[pos] == 0):
            pos += 1
            break
        p = b1 | (b2 & 0xF0) << 4
        for _ in range((b2 & 0x0F) + 3):
            c = ring[p]
            out.append(c)
            ring[r] = c
            r = (r + 1) & 0xFFF
            p = (p + 1) & 0xFFF
    return bytes(out), pos


if __name__ == '__main__':
    d = open(sys.argv[1], 'rb').read()
    skip = int(sys.argv[3], 0) if len(sys.argv) > 3 else 0
    out, used = decompress(d, skip)
    print('%s: %d -> %d bytes, consumed %d of %d' % (sys.argv[1], len(d), len(out), used, len(d)))
    if len(sys.argv) > 2:
        open(sys.argv[2], 'wb').write(out)
