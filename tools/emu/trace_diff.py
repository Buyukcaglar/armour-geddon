"""Lockstep comparison of the recompiled game against the emulator.

Runs the unpacked ARMOUR in pcemu without interrupts, recording the registers at
every basic block, and compares them with a trace written by the recompiled
build (AG_TRACE=<file> ag_headless ...). The recompiler splits blocks more
finely than unicorn, so each emulator block is matched to the next recompiled
block at the same CS:IP. Reports the first divergence with recent history.

usage: trace_diff.py <c_trace> <mode_digit> <million_insns>
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
from pcemu import PC, Exit  # noqa: E402
from run_game import game_dir  # noqa: E402
from unicorn import UC_HOOK_BLOCK  # noqa: E402
from unicorn.x86_const import (UC_X86_REG_AX, UC_X86_REG_BX, UC_X86_REG_CX, UC_X86_REG_DX,  # noqa: E402
                               UC_X86_REG_SI, UC_X86_REG_DI, UC_X86_REG_BP, UC_X86_REG_SP,
                               UC_X86_REG_CS, UC_X86_REG_DS, UC_X86_REG_ES, UC_X86_REG_SS,
                               UC_X86_REG_FLAGS, UC_X86_REG_IP)

NAMES = 'CS IP AX BX CX DX SI DI BP SP DS ES SS FL'.split()
REGS = [UC_X86_REG_AX, UC_X86_REG_BX, UC_X86_REG_CX, UC_X86_REG_DX, UC_X86_REG_SI, UC_X86_REG_DI,
        UC_X86_REG_BP, UC_X86_REG_SP, UC_X86_REG_DS, UC_X86_REG_ES, UC_X86_REG_SS]
FLAG_MASK = 0x0ED5          # CF PF AF ZF SF IF DF OF


def same(c, e):
    return c[:13] == e[:13] and (c[13] & FLAG_MASK) == (e[13] & FLAG_MASK)


def fmt(r):
    return ' '.join('%s=%04X' % (n, v) for n, v in zip(NAMES, r))


def main():
    c_path, mode, budget = sys.argv[1], sys.argv[2], int(float(sys.argv[3]) * 1e6)
    raw = open(c_path, 'rb').read()
    ctrace = [struct.unpack_from('<14H', raw, i) for i in range(0, len(raw) - 27, 28)]
    cache = os.path.join(ROOT, 'build', 'etrace_%s_%d.bin' % (mode, budget))
    if os.path.exists(cache):
        raw = open(cache, 'rb').read()
        etrace = [struct.unpack_from('<14H', raw, i) for i in range(0, len(raw) - 27, 28)]
    else:
        etrace = emulate(mode, budget)
        with open(cache, 'wb') as f:
            for e in etrace:
                f.write(struct.pack('<14H', *e))
    compare(etrace, ctrace)


def emulate(mode, budget):
    pc = PC(game_dir(), log=lambda s: None)
    pc.load_exe(os.path.join(ROOT, 'build', 'unpacked', 'dosbox', 'ARMOUR'), (' ' + mode).encode())
    etrace = []

    def on_block(uc, addr, size, _):
        cs = uc.reg_read(UC_X86_REG_CS)
        etrace.append((cs, (addr - (cs << 4)) & 0xFFFF) + tuple(uc.reg_read(r) for r in REGS)
                      + (uc.reg_read(UC_X86_REG_FLAGS),))
    pc.uc.hook_add(UC_HOOK_BLOCK, on_block)
    try:
        pc.uc.emu_start((pc.r(UC_X86_REG_CS) << 4) + pc.r(UC_X86_REG_IP), 0xFFFFFFFF, count=budget)
    except Exception as e:
        print('emulator stopped:', e)
    return etrace


def compare(etrace, ctrace):
    print('emulator blocks: %d, recompiled blocks: %d' % (len(etrace), len(ctrace)))
    # Blocks that read I/O ports (VGA status toggles per read) make the following
    # state timing dependent: differences right after them are tolerated.
    volatile = set()
    blocks_c = os.path.join(ROOT, 'build', 'recomp', 'armour_blocks.c')
    # Unicorn also reports blocks that start with a string or IN instruction after
    # executing that first instruction.
    late = set()
    late_ops = ('in ', 'movs', 'stos', 'lods', 'cmps', 'scas', 'rep', 'repne', 'insb', 'outs')
    cur = None
    first = False
    for line in open(blocks_c, encoding='utf-8'):
        if line.startswith('static void ') and line.rstrip().endswith('(void)'):
            name = line.rstrip()[12:-6]     # b_SSSS_OOOO or o_<overlay>_SSSS_OOOO
            cur = (int(name[-9:-5], 16), int(name[-4:], 16))
            first = True
        elif line.startswith('    /* ') and cur and first:
            first = False
            if line[18:].startswith(late_ops):
                late.add(cur)
        if 'port_in' in line and cur:
            volatile.add(cur)
    tolerated = 0
    j = 0
    for i, e in enumerate(etrace):
        if i and e[:2] == etrace[i - 1][:2] and tuple(e[:2]) in late:
            continue                    # unicorn reports each REP iteration as a block
        k = j
        while k < len(ctrace) and k - j < 256 and ctrace[k][:2] != e[:2]:
            k += 1
        if k >= len(ctrace) or ctrace[k][:2] != e[:2]:
            print('control flow diverges at emulator block %d' % i)
            for x in etrace[max(0, i - 6):i + 1]:
                print('  emu  ', fmt(x))
            for x in ctrace[max(0, j - 6):j + 6]:
                print('  recomp', fmt(x))
            return
        # A unicorn block may run through the first iteration of a loop the recompiler
        # splits off, so prefer a later visit of the same address whose state matches.
        m = k
        while m < len(ctrace) and m - k < 4096 and not same(ctrace[m], e):
            m += 1
        if m < len(ctrace) and m - k < 4096:
            k = m
        c = ctrace[k]
        if not same(c, e) and k > 0 and (tuple(ctrace[k - 1][:2]) in volatile or tuple(c[:2]) in volatile
                                         or tuple(c[:2]) in late):
            tolerated += 1
        elif not same(c, e):
            diff = [n for n, a, b in zip(NAMES, c, e) if a != b]
            print('state diverges at emulator block %d (%s)' % (i, ' '.join(diff)))
            for x in etrace[max(0, i - 6):i]:
                print('  emu   ', fmt(x))
            print('  emu   ', fmt(e))
            print('  recomp', fmt(c))
            return
        j = k + 1
    print('no divergence in %d blocks (%d port-read/late-report differences tolerated)' % (len(etrace), tolerated))


if __name__ == '__main__':
    main()
