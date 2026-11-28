"""Extracts SAMPLES.ENC (the digitised sounds of the Sound Blaster and Pro Audio
Spectrum drivers) to WAV files.

Layout (little endian, after LZSS decompression; see docs/formats/SOUND.md):
  header: n entries of 8 bytes, n = (offset of the first entry) / 8 (11 in the retail file)
      +0 u16 offset of the sample data (from the start of the file)
      +2 u16 length in bytes
      +4 u16 loop start (offset from the start of the file, 0 = no loop)
      +6 u16 loop length in bytes (0 = play once)
  data:   8-bit unsigned mono PCM (0x80 = silence)

The file has no sample rates: the drivers choose the playback rate every time they
start a sample (BLASTER.ENC: DSP time constant, PROAUDIO.ENC: PAS sample timer), and
the engine sounds change it with the vehicle's speed. The WAV files use the rate
BLASTER.ENC starts each sample at with the vehicle at rest (NOMINAL_RATE below);
--rate overrides it for all samples.

The driver addresses samples by number = entry index. Entries that share their data
(6, 7, 8) are written once, the others are listed as aliases. A 'smpl' chunk carries
the loop.

usage: samples.py [SAMPLES.ENC] [out_dir] [--rate HZ]
       defaults: build/data/armour/samples.enc, build/samples
"""
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Sound Blaster rate = 1000000 / (256 - time constant); values from BLASTER.ENC's
# per-object engine routines (0x140A..0x15BE) and the explosion routine (0x1312).
NOMINAL_RATE = {
    2: 6623,    # tc 0x69 = (0x1A4 + 2 * speed) / 4, object class 5
    3: 6897,    # tc 0x6F = (0x1BC + |speed| / 2) / 4, object class 0
    4: 7692,    # tc 0x7E = (0x1F8 + |speed|) / 4, object class 1
    6: 6250,    # shared with 7 and 8; tc 0x60 = (0x180 + speed / 2) / 4 as sample 8
    7: 6250,
    8: 6250,
    9: 6452,    # tc random 0x46..0x85 (5376..8130 Hz), middle value
}
DEFAULT_RATE = 6500


def parse(data):
    first = struct.unpack_from('<H', data, 0)[0]
    if first % 8 or first == 0 or first > len(data):
        raise ValueError('unexpected header: first data offset %#x' % first)
    entries = []
    for i in range(first // 8):
        off, size, loop_off, loop_len = struct.unpack_from('<4H', data, i * 8)
        if off + size > len(data):
            raise ValueError('entry %d runs past the end of the file' % i)
        if loop_len and not (off <= loop_off and loop_off + loop_len <= off + size):
            raise ValueError('entry %d: loop outside the sample' % i)
        entries.append((off, size, loop_off, loop_len))
    return entries


def wav_bytes(pcm, rate, loop=None):
    fmt = struct.pack('<HHIIHH', 1, 1, rate, rate, 1, 8)
    chunks = b'fmt ' + struct.pack('<I', len(fmt)) + fmt
    chunks += b'data' + struct.pack('<I', len(pcm)) + pcm + (b'\0' if len(pcm) & 1 else b'')
    if loop:
        start, end = loop      # sample frames, end inclusive
        smpl = struct.pack('<9I', 0, 0, 1000000000 // rate, 60, 0, 0, 0, 1, 0)
        smpl += struct.pack('<6I', 0, 0, start, end, 0, 0)
        chunks += b'smpl' + struct.pack('<I', len(smpl)) + smpl
    return b'RIFF' + struct.pack('<I', 4 + len(chunks)) + b'WAVE' + chunks


def main(argv):
    rate_all = None
    if '--rate' in argv:
        i = argv.index('--rate')
        rate_all = int(argv[i + 1])
        argv = argv[:i] + argv[i + 2:]
    src = argv[0] if argv else os.path.join(ROOT, 'build', 'data', 'armour', 'samples.enc')
    out = argv[1] if len(argv) > 1 else os.path.join(ROOT, 'build', 'samples')
    data = open(src, 'rb').read()
    entries = parse(data)
    os.makedirs(out, exist_ok=True)
    written = {}
    print('%-3s %-6s %-6s %-6s %-6s %-6s %-7s %s' % ('#', 'offset', 'length', 'loop', 'looplen',
                                                      'rate', 'seconds', 'file'))
    for i, (off, size, loop_off, loop_len) in enumerate(entries):
        key = (off, size, loop_off, loop_len)
        rate = rate_all or NOMINAL_RATE.get(i, DEFAULT_RATE)
        if key in written:
            name = '= ' + written[key]
        else:
            name = 'sample%02d.wav' % i
            loop = (loop_off - off, loop_off - off + loop_len - 1) if loop_len else None
            with open(os.path.join(out, name), 'wb') as f:
                f.write(wav_bytes(data[off:off + size], rate, loop))
            written[key] = name
        print('%-3d %06X %-6d %-6s %-6s %-6d %-7.3f %s' % (
            i, off, size, '%04X' % loop_off if loop_len else '-', loop_len or '-', rate,
            size / rate, name))
    end = max(o + s for o, s, _, _ in entries)
    print('%d entries, data ends at %#x, file size %#x' % (len(entries), end, len(data)))


if __name__ == '__main__':
    main(sys.argv[1:])
