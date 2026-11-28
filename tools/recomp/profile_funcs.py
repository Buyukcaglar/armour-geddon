"""Aggregates an AG_PROFILE block profile by function (tools/recomp/funcmap.py).

usage: profile_funcs.py <profile.txt> [top_n] [coverage files...]
Prints functions by instructions executed in their own blocks (not callees).
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import discover  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(HERE))


def function_owners(covs):
    """{(ghidra seg, off) of a block: (ghidra seg, off) of its function entry}"""
    img = discover.Image(os.path.join(ROOT, 'build', 'unpacked', 'dosbox', 'ARMOUR'))
    seeds = [img.entry] + discover.ghidra_seeds(os.path.join(ROOT, 'build', 'export', 'ARMOUR.asm'))
    for cov in covs:
        seeds += [(s, o) for s, o, raw in discover.coverage_entries(cov)
                  if raw is None or bytes(img.code(s, o, len(raw))) == raw]
    blocks = discover.discover(img, seeds, log=lambda m: None)
    entries = {img.entry}
    for (seg, off), insns in blocks.items():
        for ins in insns:
            if ins.mnemonic in ('call', 'lcall'):
                entries.update(t for t in discover.successors(ins, seg)[1:] if t in blocks)
    owner = {}
    for e in sorted(entries):
        work, seen = [e], set()
        while work:
            b = work.pop()
            if b in seen or b not in blocks or (b in entries and b != e):
                continue
            seen.add(b)
            owner.setdefault(b, e)
            last = blocks[b][-1]
            succ = discover.successors(last, b[0])
            if last.mnemonic in ('call', 'lcall'):
                succ = succ[:1]
            work += succ + discover.jump_table(img, last, b[0])
    g = discover.GHIDRA_DELTA
    return {((s + g) & 0xFFFF, o): ((es + g) & 0xFFFF, eo) for (s, o), (es, eo) in owner.items()}


def main():
    prof = sys.argv[1]
    top = int(sys.argv[2]) if len(sys.argv) > 2 else 40
    owner = function_owners(sys.argv[3:])
    per = {}
    total = 0
    for line in open(prof):
        a, n, insns = line.split()
        s, o = (int(x, 16) for x in a.split(':'))
        f = owner.get((s, o), ('overlay' if s >= 0x4E15 or 0x20A8 <= s < 0x20A8 + 0x300 else '?', a))
        d = per.setdefault(f, [0, 0])
        d[0] += int(n)
        d[1] += int(insns)
        total += int(insns)
    print('%d instructions profiled' % total)
    for f, (n, insns) in sorted(per.items(), key=lambda kv: -kv[1][1])[:top]:
        name = '%04X:%04X' % f if isinstance(f[0], int) else '%s %s' % f
        print('%-16s %6.2f%%  %12d insns %10d blocks run' % (name, 100.0 * insns / total, insns, n))


if __name__ == '__main__':
    main()
