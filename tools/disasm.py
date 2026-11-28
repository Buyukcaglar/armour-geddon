"""Disassembles the unpacked ARMOUR image (relocated as loaded) at a Ghidra address.

usage: disasm.py <SEG:OFF> [bytes=0x100] [exe=ARMOUR]
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, 'recomp'))
import discover  # noqa: E402


def main():
    seg, off = (int(x, 16) for x in sys.argv[1].split(':'))
    n = int(sys.argv[2], 0) if len(sys.argv) > 2 else 0x100
    exe = sys.argv[3] if len(sys.argv) > 3 else 'ARMOUR'
    root = os.path.dirname(HERE)
    img = discover.Image(os.path.join(root, 'build', 'unpacked', 'dosbox', exe))
    rseg = (seg - discover.GHIDRA_DELTA) & 0xFFFF
    code = bytes(img.code(rseg, off, n))
    for i in img.md.disasm(code, off):
        print('%04X:%04X  %-14s %s %s' % (seg, i.address, i.bytes.hex(), i.mnemonic, i.op_str))


if __name__ == '__main__':
    main()
