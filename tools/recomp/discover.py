"""Code discovery for the static recompiler.

Loads an unpacked MZ image as DOS would at a fixed load segment (relocations
applied) and finds basic blocks by recursive descent from seed addresses:
the program entry, Ghidra's function entries and emulator coverage.

Addresses are (segment, offset) pairs in *run-time* segments (load segment
0x0800, as in tools/emu). Ghidra segments are converted with GHIDRA_DELTA.
"""
import os
import re
import struct
import sys

from capstone import Cs, CS_ARCH_X86, CS_MODE_16
from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_REG_CS, X86_REG_INVALID

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE)))

LOAD_SEG = 0x0800
GHIDRA_DELTA = 0x1000 - LOAD_SEG

COND_JUMPS = {'je', 'jne', 'jb', 'jae', 'jbe', 'ja', 'jl', 'jge', 'jle', 'jg', 'js', 'jns',
              'jo', 'jno', 'jp', 'jnp', 'jcxz', 'loop', 'loope', 'loopne'}
ENDS = {'ret', 'retf', 'iret', 'jmp', 'ljmp', 'hlt'}


class Image:
    def __init__(self, path, load_seg=LOAD_SEG):
        d = open(path, 'rb').read()
        last, pages, nrel, hdr = struct.unpack_from('<4H', d, 2)
        size = pages * 512 - ((512 - last) if last else 0)
        self.load_seg = load_seg
        self.image = bytearray(d[hdr * 16:size])
        reloff = struct.unpack_from('<H', d, 0x18)[0]
        self.reloc_words = set()
        for i in range(nrel):
            off, seg = struct.unpack_from('<HH', d, reloff + 4 * i)
            p = seg * 16 + off
            self.reloc_words.add(p)
            struct.pack_into('<H', self.image, p, (struct.unpack_from('<H', self.image, p)[0] + load_seg) & 0xFFFF)
        ip, cs = struct.unpack_from('<HH', d, 0x14)
        self.entry = ((cs + load_seg) & 0xFFFF, ip)
        self.base = load_seg * 16
        self.md = Cs(CS_ARCH_X86, CS_MODE_16)
        self.md.detail = True

    def contains(self, seg, off):
        return 0 <= ((seg << 4) + off) - self.base < len(self.image)

    def code(self, seg, off, n):
        lin = (seg << 4) + off - self.base
        return self.image[lin:lin + n]

    def insn(self, seg, off):
        lin = (seg << 4) + off - self.base
        for i in self.md.disasm(bytes(self.image[lin:lin + 16]), off, 1):
            return i
        return None


def successors(ins, seg):
    """Static successors of an instruction: list of (seg, off), plus a flag for fall-through."""
    m = ins.mnemonic
    nxt = (seg, (ins.address + ins.size) & 0xFFFF)
    if m in COND_JUMPS:
        return [(seg, ins.operands[0].imm & 0xFFFF), nxt]
    if m == 'jmp':
        op = ins.operands[0]
        return [(seg, op.imm & 0xFFFF)] if op.type == X86_OP_IMM else []
    if m == 'ljmp':
        if len(ins.operands) == 2 and ins.operands[0].type == X86_OP_IMM:
            return [(ins.operands[0].imm & 0xFFFF, ins.operands[1].imm & 0xFFFF)]
        return []
    if m in ('call', 'lcall'):
        targets = [nxt]
        if m == 'call' and ins.operands[0].type == X86_OP_IMM:
            targets.append((seg, ins.operands[0].imm & 0xFFFF))
        if m == 'lcall' and len(ins.operands) == 2 and ins.operands[0].type == X86_OP_IMM:
            targets.append((ins.operands[0].imm & 0xFFFF, ins.operands[1].imm & 0xFFFF))
        return targets
    if m in ENDS:
        return []
    return [nxt]


def jump_table(img, ins, seg):
    """Targets of `jmp/call word ptr cs:[reg + table]`: the words of the table, read
    until the table would run into the lowest target found so far (tables sit before
    or apart from their code) or a target does not decode."""
    if ins.mnemonic not in ('jmp', 'call') or len(ins.operands) != 1:
        return []
    op = ins.operands[0]
    if op.type != X86_OP_MEM or op.size != 2 or op.mem.segment != X86_REG_CS:
        return []
    if op.mem.base == X86_REG_INVALID and op.mem.index == X86_REG_INVALID:
        return []
    table = op.mem.disp & 0xFFFF
    targets = []
    limit = 0x10000
    for k in range(256):
        at = table + 2 * k
        if at + 2 > limit or not img.contains(seg, at + 1):
            break
        lin = (seg << 4) + at - img.base
        w = img.image[lin] | img.image[lin + 1] << 8
        if not img.contains(seg, w) or img.insn(seg, w) is None:
            break
        targets.append((seg, w))
        if w > table:
            limit = min(limit, w)
    return targets


def discover(img, seeds, log=print, tables=True):
    """Returns {(seg, off): [instructions]} for every basic block reachable from seeds.
    With `tables`, CS-relative jump tables are followed too."""
    starts = set()
    insns = {}
    work = [s for s in seeds if img.contains(*s)]
    seen = set()
    while work:
        seg, off = work.pop()
        if (seg, off) in seen:
            continue
        seen.add((seg, off))
        starts.add((seg, off))
        while True:
            if (seg, off) in insns:
                break
            ins = img.insn(seg, off)
            if ins is None:
                log('[discover] undecodable at %04X:%04X' % (seg, off))
                break
            insns[(seg, off)] = ins
            if ins.mnemonic == 'int':
                starts.add((seg, off))  # a blocking DOS/BIOS call re-executes its INT
            succ = successors(ins, seg)
            nxt = (seg, (off + ins.size) & 0xFFFF)
            branch = [s for s in succ if s != nxt]
            if tables:
                branch += jump_table(img, ins, seg)
            for s in branch:
                if img.contains(*s):
                    work.append(s)
                    starts.add(s)
            if nxt not in succ:
                break
            # jmp to the next instruction (prefetch queue flush after self-modification)
            # still ends the block: its target starts a new one
            if ins.mnemonic in COND_JUMPS or ins.mnemonic in ('call', 'lcall', 'int', 'jmp', 'ljmp'):
                starts.add(nxt)
            off = nxt[1]
    # split into blocks
    blocks = {}
    for st in sorted(starts):
        if st not in insns:
            continue
        seg, off = st
        lst = []
        while (seg, off) in insns:
            ins = insns[(seg, off)]
            lst.append(ins)
            succ = successors(ins, seg)
            nxt = (seg, (off + ins.size) & 0xFFFF)
            off = nxt[1]
            if nxt not in succ or (seg, off) in starts or ins.mnemonic in ('call', 'lcall', 'int', 'into'):
                break
        blocks[st] = lst
    return blocks


def ghidra_seeds(asm_path):
    seeds = []
    for m in re.finditer(r'^; ---- function \w+_([0-9a-f]{4})_([0-9a-f]{4})', open(asm_path, encoding='utf-8').read(), re.M):
        seeds.append(((int(m.group(1), 16) - GHIDRA_DELTA) & 0xFFFF, int(m.group(2), 16)))
    return seeds


def coverage_entries(path):
    """(seg, off, code bytes or None) per line of an emulator coverage file."""
    out = []
    for line in open(path):
        f = line.split()
        s, o = f[0].split(':')
        raw = bytes.fromhex(f[2]) if len(f) > 2 else None
        out.append(((int(s, 16) - GHIDRA_DELTA) & 0xFFFF, int(o, 16), raw))
    return out


def coverage_seeds(path):
    seeds = []
    for line in open(path):
        so = line.split()[0]
        s, o = so.split(':')
        seeds.append(((int(s, 16) - GHIDRA_DELTA) & 0xFFFF, int(o, 16)))
    return seeds


if __name__ == '__main__':
    root = os.path.dirname(os.path.dirname(HERE))
    img = Image(os.path.join(root, 'build', 'unpacked', 'dosbox', 'ARMOUR'))
    seeds = [img.entry] + ghidra_seeds(os.path.join(root, 'build', 'export', 'ARMOUR.asm'))
    for cov in sys.argv[1:]:
        seeds += coverage_seeds(cov)
    blocks = discover(img, seeds, log=lambda s: None)
    n = sum(len(b) for b in blocks.values())
    segs = {}
    for (s, o), b in blocks.items():
        segs[s] = segs.get(s, 0) + len(b)
    print('%d blocks, %d instructions' % (len(blocks), n))
    for s in sorted(segs):
        print('  seg %04X (ghidra %04X): %d instructions' % (s, s + GHIDRA_DELTA, segs[s]))
    mn = {}
    for b in blocks.values():
        for i in b:
            k = i.mnemonic
            mn[k] = mn.get(k, 0) + 1
    print(' '.join('%s:%d' % kv for kv in sorted(mn.items(), key=lambda kv: -kv[1])))
