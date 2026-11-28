"""Helpers for working with an unpacked MZ image: load, x-ref search, disassembly."""
import struct, sys
from capstone import Cs, CS_ARCH_X86, CS_MODE_16

class MZ:
    def __init__(self, path):
        d = open(path, 'rb').read()
        last, pages, nrel, hdrpar = struct.unpack_from('<4H', d, 2)
        size = pages * 512 - ((512 - last) if last else 0)
        self.image = d[hdrpar * 16:size]
        self.overlay = d[size:]
        reloff = struct.unpack_from('<H', d, 0x18)[0]
        self.relocs = [struct.unpack_from('<HH', d, reloff + 4 * i) for i in range(nrel)]
        self.ip, self.cs = struct.unpack_from('<HH', d, 0x14)
        self.ss, self.sp = struct.unpack_from('<HH', d, 0x0E)[0], struct.unpack_from('<H', d, 0x10)[0]
        self.md = Cs(CS_ARCH_X86, CS_MODE_16)

    def lin(self, seg, off):
        return seg * 16 + off

    def word(self, a):
        return struct.unpack_from('<H', self.image, a)[0]

    def dis(self, seg, off, n=40, stop_ret=False):
        out = []
        for ins in self.md.disasm(self.image[self.lin(seg, off):self.lin(seg, off) + n * 8], off):
            out.append('%04X:%04X  %-20s %s %s' % (seg, ins.address, ins.bytes.hex(), ins.mnemonic, ins.op_str))
            if len(out) >= n or (stop_ret and ins.mnemonic in ('ret', 'retf', 'iret')):
                break
        return '\n'.join(out)

    def segments(self):
        """Distinct segment values found at relocation targets (the program's segments)."""
        segs = set()
        for o, s in self.relocs:
            segs.add(self.word(s * 16 + o))
        return sorted(segs)

if __name__ == '__main__':
    m = MZ(sys.argv[1])
    print('entry %04X:%04X stack %04X:%04X image %d relocs %d overlay %d' % (m.cs, m.ip, m.ss, m.sp, len(m.image), len(m.relocs), len(m.overlay)))
    print('segments:', ' '.join('%04X' % s for s in m.segments()))
