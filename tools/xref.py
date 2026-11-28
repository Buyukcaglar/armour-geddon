"""Instructions that use a constant (immediate or displacement) in ARMOUR's code,
over everything the recompiler's discovery finds.

usage: xref.py <hex value> [more values...]
Prints Ghidra addresses with the enclosing function (tools/recomp/funcmap.py).
"""
import os
import sys

from capstone.x86 import X86_OP_IMM, X86_OP_MEM

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, 'recomp'))
import discover  # noqa: E402
from profile_funcs import function_owners  # noqa: E402

ROOT = os.path.dirname(HERE)
COVERAGE = [os.path.join(ROOT, 'build', f) for f in ('coverage_vga.txt', 'cov_v0.txt', 'cov_e1.txt')]


def main():
    values = {int(v, 16) for v in sys.argv[1:]}
    covs = [c for c in COVERAGE if os.path.exists(c)]
    img = discover.Image(os.path.join(ROOT, 'build', 'unpacked', 'dosbox', 'ARMOUR'))
    seeds = [img.entry] + discover.ghidra_seeds(os.path.join(ROOT, 'build', 'export', 'ARMOUR.asm'))
    for cov in covs:
        seeds += [(s, o) for s, o, raw in discover.coverage_entries(cov)
                  if raw is None or bytes(img.code(s, o, len(raw))) == raw]
    blocks = discover.discover(img, seeds, log=lambda m: None)
    owner = function_owners(covs)
    g = discover.GHIDRA_DELTA
    hits = []
    for (seg, off), insns in blocks.items():
        for ins in insns:
            for op in ins.operands:
                v = op.imm & 0xFFFF if op.type == X86_OP_IMM else \
                    op.mem.disp & 0xFFFF if op.type == X86_OP_MEM else None
                if v in values:
                    gs = (seg + g) & 0xFFFF
                    f = owner.get((gs, off))
                    hits.append((gs, ins.address, '%04X:%04X  %-24s in %s' % (
                        gs, ins.address, ins.mnemonic + ' ' + ins.op_str,
                        '%04X:%04X' % f if f else '?')))
                    break
    for h in sorted(set(hits)):
        print(h[2])


if __name__ == '__main__':
    main()
