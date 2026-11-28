"""Function map of ARMOUR, for naming functions before rewriting them in C.

Functions are the entry point plus every call target found by the recompiler's
discovery (Ghidra functions and coverage as seeds). A function's body is what its
entry reaches without following calls. Per function the map lists size, callers,
callees, interrupts, I/O ports and the strings it points at (DS:imm16 with a
printable zero-terminated string there).

usage: funcmap.py <out.txt> [coverage files...]
Addresses are Ghidra segments (run time + 0x800), as in build/export/ARMOUR.asm.
"""
import os
import sys

from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_REG_DX, X86_REG_INVALID

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import discover  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(HERE))
DS = 0x3615                             # run-time data segment
G = discover.GHIDRA_DELTA


def gname(seg, off):
    return '%04X:%04X' % ((seg + G) & 0xFFFF, off)


def string_at(img, seg, off):
    lin = (seg << 4) + off - img.base
    if not 0 <= lin < len(img.image):
        return None
    end = img.image.find(b'\0', lin, lin + 80)
    if end < 0 or end - lin < 4:
        return None
    s = bytes(img.image[lin:end])
    if all(32 <= c < 127 for c in s) and sum(c.isalpha() for c in s.decode()) >= 3:
        return s.decode()
    return None


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'build', 'funcmap.txt')
    img = discover.Image(os.path.join(ROOT, 'build', 'unpacked', 'dosbox', 'ARMOUR'))
    seeds = [img.entry] + discover.ghidra_seeds(os.path.join(ROOT, 'build', 'export', 'ARMOUR.asm'))
    for cov in sys.argv[2:]:
        seeds += [(s, o) for s, o, raw in discover.coverage_entries(cov)
                  if raw is None or bytes(img.code(s, o, len(raw))) == raw]
    blocks = discover.discover(img, seeds, log=lambda m: None)

    entries = {img.entry}
    for (seg, off), insns in blocks.items():
        for ins in insns:
            if ins.mnemonic in ('call', 'lcall'):
                for t in discover.successors(ins, seg)[1:]:
                    if t in blocks:
                        entries.add(t)

    funcs = {}
    owner = {}
    for e in sorted(entries):
        body, work = set(), [e]
        while work:
            b = work.pop()
            if b in body or b not in blocks or (b in entries and b != e):
                continue
            body.add(b)
            seg = b[0]
            last = blocks[b][-1]
            succ = discover.successors(last, seg)
            if last.mnemonic in ('call', 'lcall'):
                succ = succ[:1]          # only the return point
            succ += discover.jump_table(img, last, seg)
            work += succ
        funcs[e] = body
        for b in body:
            owner.setdefault(b, e)

    info = {}
    for e, body in funcs.items():
        d = info[e] = {'size': 0, 'calls': set(), 'ints': set(), 'ports': set(), 'strings': set(),
                       'far': False}
        for b in body:
            seg = b[0]
            for ins in blocks[b]:
                d['size'] += ins.size
                m = ins.mnemonic
                if m in ('call', 'lcall'):
                    for t in discover.successors(ins, seg)[1:]:
                        if t in entries:
                            d['calls'].add(t)
                elif m == 'int':
                    d['ints'].add(ins.operands[0].imm & 0xFF)
                elif m in ('in', 'out'):
                    for op in ins.operands:
                        if op.type == X86_OP_IMM:
                            d['ports'].add('%02X' % (op.imm & 0xFF))
                        elif op.reg == X86_REG_DX:
                            d['ports'].add('dx')
                elif m in ('retf', 'iret'):
                    d['far'] = True
                for op in ins.operands:
                    v = None
                    if op.type == X86_OP_IMM and m in ('mov', 'push', 'lea'):
                        v = op.imm & 0xFFFF
                    elif op.type == X86_OP_MEM and op.mem.base == X86_REG_INVALID and m == 'lea':
                        v = op.mem.disp & 0xFFFF
                    if v is not None and v >= 0x100:
                        s = string_at(img, DS, v)
                        if s:
                            d['strings'].add(s[:40])
    callers = {e: set() for e in funcs}
    for e, d in info.items():
        for t in d['calls']:
            callers.setdefault(t, set()).add(e)

    with open(out, 'w', encoding='utf-8', newline='\n') as f:
        f.write('# entry      size  callers callees  far  ints   ports   strings\n')
        for e in sorted(funcs):
            d = info[e]
            f.write('%s %6d %7d %7d  %-3s  %-6s %-7s %s\n' % (
                gname(*e), d['size'], len(callers.get(e, ())), len(d['calls']), 'F' if d['far'] else '',
                ','.join('%02X' % i for i in sorted(d['ints'])) or '-',
                ','.join(sorted(d['ports'])) or '-',
                ' | '.join(sorted(d['strings']))[:120]))
        f.write('\n# call graph: function -> callees\n')
        for e in sorted(funcs):
            if info[e]['calls']:
                f.write('%s -> %s\n' % (gname(*e), ' '.join(gname(*t) for t in sorted(info[e]['calls']))))
    print('%d functions, %d blocks -> %s' % (len(funcs), len(blocks), out))


if __name__ == '__main__':
    main()
