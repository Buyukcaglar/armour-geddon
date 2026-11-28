"""LZHUF decompressor for the films in FILM's SHADOW archive (.ENZ members).

FILM's archive members are not compressed with the LZSS of ARMOUR's archive
(tools/lzss.py) but with LZHUF (Okumura/Yoshizaki 1988: LZSS with adaptive Huffman
coding), decoded by FILM at 0800:04D1 (run-time segments, load segment 0x0800):

  * u32 little-endian: decompressed size (0800:0541), then the bit stream;
  * bits are read MSB first from 16-bit big-endian words (0800:088B);
  * 314 symbols (0x13A): 0-255 literal bytes, 256-313 match length 3..60;
  * adaptive Huffman tree of 627 nodes (0x273), rebuilt when the root frequency
    reaches 0x8000 (0800:06CF);
  * match position: upper 6 bits through the fixed d_code/d_len tables
    (FILM 0800:2CD8 / 2DD8, the standard LZHUF tables), lower 6 bits plain;
  * 4096-byte ring buffer filled with spaces (0x20), writing starts at 0xFC4 (N-F).

usage: lzhuf.py <in> <out>     (decompress one raw member)
"""
import struct
import sys

N = 4096
F = 60
THRESHOLD = 2
N_CHAR = 256 - THRESHOLD + F      # 314
T = N_CHAR * 2 - 1                # 627
R = T - 1
MAX_FREQ = 0x8000

# The standard LZHUF position tables (identical to FILM 0800:2CD8 d_code / 2DD8 d_len,
# which the decoder there indexes as [bx+2DD8] for the code and [bx+2CD8] for the length).
D_CODE = bytes([0x00] * 32 + [0x01] * 16 + [0x02] * 16 + [0x03] * 16 + [0x04] * 8 + [0x05] * 8 +
               [0x06] * 8 + [0x07] * 8 + [0x08] * 8 + [0x09] * 8 + [0x0A] * 8 + [0x0B] * 8 +
               [0x0C] * 4 + [0x0D] * 4 + [0x0E] * 4 + [0x0F] * 4 + [0x10] * 4 + [0x11] * 4 +
               [0x12] * 4 + [0x13] * 4 + [0x14] * 4 + [0x15] * 4 + [0x16] * 4 + [0x17] * 4 +
               [0x18] * 2 + [0x19] * 2 + [0x1A] * 2 + [0x1B] * 2 + [0x1C] * 2 + [0x1D] * 2 +
               [0x1E] * 2 + [0x1F] * 2 + [0x20] * 2 + [0x21] * 2 + [0x22] * 2 + [0x23] * 2 +
               [0x24] * 2 + [0x25] * 2 + [0x26] * 2 + [0x27] * 2 + [0x28] * 2 + [0x29] * 2 +
               [0x2A] * 2 + [0x2B] * 2 + [0x2C] * 2 + [0x2D] * 2 + [0x2E] * 2 + [0x2F] * 2 +
               list(range(0x30, 0x40)))
D_LEN = bytes([3] * 32 + [4] * 48 + [5] * 64 + [6] * 48 + [7] * 48 + [8] * 16)


def decompress(src, pos=0):
    """Decodes one LZHUF stream starting at src[pos]; returns the bytes."""
    size = struct.unpack_from('<I', src, pos)[0]
    pos += 4
    n_src = len(src)
    freq = [0] * (T + 1)
    prnt = [0] * (T + N_CHAR)
    son = [0] * T
    for i in range(N_CHAR):
        freq[i] = 1
        son[i] = i + T
        prnt[i + T] = i
    i, j = 0, N_CHAR
    while j <= R:
        freq[j] = freq[i] + freq[i + 1]
        son[j] = i
        prnt[i] = prnt[i + 1] = j
        i += 2
        j += 1
    freq[T] = 0xFFFF
    prnt[R] = 0

    bitbuf = 0
    bitlen = 0

    def getbit():
        nonlocal bitbuf, bitlen, pos
        if bitlen == 0:
            hi = src[pos] if pos < n_src else 0
            lo = src[pos + 1] if pos + 1 < n_src else 0
            pos += 2
            bitbuf = hi << 8 | lo
            bitlen = 16
        bitlen -= 1
        bit = bitbuf >> 15 & 1
        bitbuf = bitbuf << 1 & 0xFFFF
        return bit

    def getbits(n):
        v = 0
        for _ in range(n):
            v = v << 1 | getbit()
        return v

    def reconst():
        j = 0
        for i in range(T):
            if son[i] >= T:
                freq[j] = (freq[i] + 1) // 2
                son[j] = son[i]
                j += 1
        i, j = 0, N_CHAR
        while j < T:
            k = i + 1
            f = freq[j] = freq[i] + freq[k]
            k = j - 1
            while f < freq[k]:
                k -= 1
            k += 1
            freq[k + 1:j + 1] = freq[k:j]
            freq[k] = f
            son[k + 1:j + 1] = son[k:j]
            son[k] = i
            i += 2
            j += 1
        for i in range(T):
            k = son[i]
            if k >= T:
                prnt[k] = i
            else:
                prnt[k] = prnt[k + 1] = i

    def update(c):
        if freq[R] == MAX_FREQ:
            reconst()
        c = prnt[c + T]
        while True:
            freq[c] += 1
            k = freq[c]
            l = c + 1
            if k > freq[l]:
                while k > freq[l + 1]:
                    l += 1
                freq[c] = freq[l]
                freq[l] = k
                i = son[c]
                prnt[i] = l
                if i < T:
                    prnt[i + 1] = l
                j = son[l]
                son[l] = i
                prnt[j] = c
                if j < T:
                    prnt[j + 1] = c
                son[c] = j
                c = l
            c = prnt[c]
            if c == 0:
                break

    ring = bytearray(b' ' * N)
    r = N - F
    out = bytearray()
    while len(out) < size and pos <= n_src + 2:     # stop on truncated or foreign input
        c = son[R]
        while c < T:
            c = son[c + getbit()]
        c -= T
        update(c)
        if c < 256:
            out.append(c)
            ring[r] = c
            r = (r + 1) & (N - 1)
        else:
            i = getbits(8)
            hi = D_CODE[i] << 6
            extra = D_LEN[i] - 2
            i = ((i << extra) | getbits(extra)) & 0x3F
            p = (r - (hi | i) - 1) & (N - 1)
            for k in range(c - 255 + THRESHOLD):
                b = ring[(p + k) & (N - 1)]
                out.append(b)
                ring[r] = b
                r = (r + 1) & (N - 1)
    del out[size:]
    return bytes(out)


def main():
    data = open(sys.argv[1], 'rb').read()
    open(sys.argv[2], 'wb').write(decompress(data))


if __name__ == '__main__':
    main()
