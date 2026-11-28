"""Static recompiler: translates the discovered basic blocks of ARMOUR into C.

Every block becomes `static void b_SSSS_OOOO(void)` that executes the block's
instructions against the runtime state declared in src/recomp/rt.h and leaves
the next CS:IP in cpu.cs/cpu.ip. A generated, sorted table maps CS:IP to block
functions for the dispatcher. CALL/RET/INT use the emulated stack exactly like
the original, so the hand-written assembly's stack tricks keep working.

usage: lift.py <out.c> [coverage files...]
"""
import os
import sys

from capstone.x86 import (X86_OP_REG, X86_OP_IMM, X86_OP_MEM, X86_REG_AL, X86_REG_AH, X86_REG_AX,
                          X86_REG_BL, X86_REG_BH, X86_REG_BX, X86_REG_CL, X86_REG_CH, X86_REG_CX,
                          X86_REG_DL, X86_REG_DH, X86_REG_DX, X86_REG_SI, X86_REG_DI, X86_REG_BP,
                          X86_REG_SP, X86_REG_CS, X86_REG_DS, X86_REG_ES, X86_REG_SS, X86_REG_INVALID,
                          X86_PREFIX_REP, X86_PREFIX_REPNE)

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import discover  # noqa: E402

REG = {
    X86_REG_AL: ('cpu.al', 8), X86_REG_AH: ('cpu.ah', 8), X86_REG_AX: ('cpu.ax', 16),
    X86_REG_BL: ('cpu.bl', 8), X86_REG_BH: ('cpu.bh', 8), X86_REG_BX: ('cpu.bx', 16),
    X86_REG_CL: ('cpu.cl', 8), X86_REG_CH: ('cpu.ch', 8), X86_REG_CX: ('cpu.cx', 16),
    X86_REG_DL: ('cpu.dl', 8), X86_REG_DH: ('cpu.dh', 8), X86_REG_DX: ('cpu.dx', 16),
    X86_REG_SI: ('cpu.si', 16), X86_REG_DI: ('cpu.di', 16), X86_REG_BP: ('cpu.bp', 16),
    X86_REG_SP: ('cpu.sp', 16), X86_REG_CS: ('cpu.cs', 16), X86_REG_DS: ('cpu.ds', 16),
    X86_REG_ES: ('cpu.es', 16), X86_REG_SS: ('cpu.ss', 16),
}
SEGREG = {X86_REG_CS: 'cpu.cs', X86_REG_DS: 'cpu.ds', X86_REG_ES: 'cpu.es', X86_REG_SS: 'cpu.ss'}

COND = {
    'je': 'cpu.zf', 'jne': '!cpu.zf', 'jb': 'cpu.cf', 'jae': '!cpu.cf', 'jbe': '(cpu.cf || cpu.zf)',
    'ja': '(!cpu.cf && !cpu.zf)', 'jl': '(cpu.sf != cpu.of)', 'jge': '(cpu.sf == cpu.of)',
    'jle': '(cpu.zf || cpu.sf != cpu.of)', 'jg': '(!cpu.zf && cpu.sf == cpu.of)', 'js': 'cpu.sf',
    'jns': '!cpu.sf', 'jo': 'cpu.of', 'jno': '!cpu.of', 'jp': 'cpu.pf', 'jnp': '!cpu.pf',
}
ALU = {'add': 'add', 'adc': 'adc', 'sub': 'sub', 'sbb': 'sbb', 'and': 'and', 'or': 'or', 'xor': 'xor'}
SHIFT = {'shl': 'shl', 'sal': 'shl', 'shr': 'shr', 'sar': 'sar', 'rol': 'rol', 'ror': 'ror',
         'rcl': 'rcl', 'rcr': 'rcr'}


class Unsupported(Exception):
    pass


class Lifter:
    def __init__(self, seg, patched=frozenset()):
        self.seg = seg
        self.patched = patched      # linear addresses of code bytes the program rewrites
        self.live_imm = None        # (address, size) of the current patched immediate

    # ---- operands ------------------------------------------------------------
    def override(self, ins):
        """Segment override prefix as a C expression (capstone omits the operands of
        some implicit-operand instructions such as `cs: xlatb`)."""
        for b in ins.bytes:
            if b == 0x2E:
                return '0x%04X' % self.seg
            if b in (0x26, 0x36, 0x3E):
                return {0x26: 'cpu.es', 0x36: 'cpu.ss', 0x3E: 'cpu.ds'}[b]
            if b not in (0xF0, 0xF2, 0xF3):
                return None
        return None

    def ea(self, mem, ins):
        parts = []
        if mem.base != X86_REG_INVALID:
            parts.append(REG[mem.base][0])
        if mem.index != X86_REG_INVALID:
            parts.append(REG[mem.index][0])
        if mem.disp or not parts:
            parts.append('0x%04X' % (mem.disp & 0xFFFF))
        off = '(uint16_t)(%s)' % ' + '.join(parts) if len(parts) > 1 else parts[0]
        if mem.segment != X86_REG_INVALID:
            seg = SEGREG[mem.segment]
        elif mem.base in (X86_REG_BP,):
            seg = 'cpu.ss'
        else:
            seg = 'cpu.ds'
        if seg == 'cpu.cs':
            seg = '0x%04X' % self.seg
        return seg, off

    def read(self, op, ins, size=None):
        size = size or op.size * 8
        if op.type == X86_OP_REG:
            return REG[op.reg][0]
        if op.type == X86_OP_IMM:
            if self.live_imm:       # self-modified operand: read it from the code
                addr, n = self.live_imm
                v = '%s(0x%04X, 0x%04X)' % ('rb' if n == 1 else 'rw', self.seg, addr)
                return v if n * 8 >= size else '(uint%d_t)(int8_t)%s' % (size, v)
            return '0x%X' % (op.imm & ((1 << size) - 1))
        seg, off = self.ea(op.mem, ins)
        return '%s(%s, %s)' % ('rb' if size == 8 else 'rw', seg, off)

    def write(self, op, ins, value, size=None):
        size = size or op.size * 8
        if op.type == X86_OP_REG:
            r = REG[op.reg][0]
            if op.reg == X86_REG_SS:
                return '%s = %s; cpu.irq_inhibit = 1;' % (r, value)
            return '%s = %s;' % (r, value)
        seg, off = self.ea(op.mem, ins)
        return '%s(%s, %s, %s);' % ('wb' if size == 8 else 'ww', seg, off, value)

    # ---- instructions ----------------------------------------------------------
    def lift(self, ins):
        """Returns (C statements, terminates_block)."""
        self.live_imm = None
        lin = (self.seg << 4) + ins.address
        hit = [b for b in range(ins.size) if lin + b in self.patched]
        if hit:
            if not ins.imm_size or not all(ins.imm_offset <= b < ins.imm_offset + ins.imm_size for b in hit):
                raise Unsupported('self-modified bytes outside the immediate')
            self.live_imm = ((ins.address + ins.imm_offset) & 0xFFFF, ins.imm_size)
        m = ins.mnemonic
        ops = ins.operands
        nxt = (ins.address + ins.size) & 0xFFFF
        op0 = ops[0] if ops else None
        size = op0.size * 8 if op0 is not None else 16
        sfx = '8' if size == 8 else '16'
        rep = X86_PREFIX_REP in ins.prefix
        repne = X86_PREFIX_REPNE in ins.prefix
        b0 = ins.bytes[0]
        prefixes = {0xF2, 0xF3, 0x26, 0x2E, 0x36, 0x3E}
        opc = next(b for b in ins.bytes if b not in prefixes)

        if m.startswith('rep ') or m.startswith('repe ') or m.startswith('repne '):
            m = m.split()[1]
        if m == 'mov':
            return [self.write(op0, ins, self.read(ops[1], ins, size), size)], False
        if m in ALU:
            r = 'f_%s%s(%s, %s)' % (ALU[m], sfx, self.read(op0, ins), self.read(ops[1], ins, size))
            return [self.write(op0, ins, r)], False
        if m == 'cmp':
            return ['f_sub%s(%s, %s);' % (sfx, self.read(op0, ins), self.read(ops[1], ins, size))], False
        if m == 'test':
            return ['f_and%s(%s, %s);' % (sfx, self.read(op0, ins), self.read(ops[1], ins, size))], False
        if m in ('inc', 'dec', 'neg', 'not'):
            return [self.write(op0, ins, 'f_%s%s(%s)' % (m, sfx, self.read(op0, ins)))], False
        if m in SHIFT:
            cnt = self.read(ops[1], ins, 8) if len(ops) > 1 else '1'
            return [self.write(op0, ins, 'f_%s%s(%s, %s)' % (SHIFT[m], sfx, self.read(op0, ins), cnt))], False
        if m == 'xchg':
            a, b = self.read(op0, ins), self.read(ops[1], ins)
            return ['{ uint%s_t t = %s;' % (size, a), self.write(op0, ins, b), self.write(ops[1], ins, 't'), '}'], False
        if m == 'lea':
            seg, off = self.ea(ops[1].mem, ins)
            return [self.write(op0, ins, off)], False
        if m in ('les', 'lds'):
            seg, off = self.ea(ops[1].mem, ins)
            sreg = 'cpu.es' if m == 'les' else 'cpu.ds'
            return ['{ uint16_t o = %s; uint16_t s = %s;' % (off, seg),
                    self.write(op0, ins, 'rw(s, o)'), '%s = rw(s, (uint16_t)(o + 2)); }' % sreg], False
        if m == 'push':
            if op0.type == X86_OP_IMM:
                return ['push16(0x%X);' % (op0.imm & 0xFFFF)], False
            if op0.type == X86_OP_REG and op0.reg == X86_REG_SP:
                return ['push16((uint16_t)(cpu.sp - 2));'], False   # 286 pushes the new SP
            return ['push16(%s);' % self.read(op0, ins, 16)], False
        if m == 'pop':
            if op0.type == X86_OP_MEM:
                return ['{ uint16_t v = pop16();', self.write(op0, ins, 'v', 16), '}'], False
            return [self.write(op0, ins, 'pop16()', 16)], False
        if m == 'pushf':
            return ['push16(get_flags());'], False
        if m == 'popf':
            return ['set_flags(pop16());'], False
        if m == 'pushaw' or opc == 0x60:
            return ['pusha();'], False
        if m == 'popaw' or opc == 0x61:
            return ['popa();'], False
        if opc == 0x98:
            return ['cpu.ax = (uint16_t)(int16_t)(int8_t)cpu.al;'], False
        if opc == 0x99:
            return ['cpu.dx = (cpu.ax & 0x8000) ? 0xFFFF : 0;'], False
        if m in ('mul', 'imul', 'div', 'idiv'):
            if len(ops) == 1:
                return ['f_%s%s(%s);' % (m, sfx, self.read(op0, ins))], False
            if m == 'imul':  # 286: imul r16, r/m16, imm
                src = self.read(ops[1], ins, 16)
                imm = self.read(ops[2], ins, 16) if len(ops) > 2 else self.read(op0, ins, 16)
                return [self.write(op0, ins, 'f_imul3(%s, %s)' % (src, imm), 16)], False
        if m == 'clc':
            return ['cpu.cf = 0;'], False
        if m == 'stc':
            return ['cpu.cf = 1;'], False
        if m == 'cmc':
            return ['cpu.cf ^= 1;'], False
        if m == 'cld':
            return ['cpu.df = 0;'], False
        if m == 'std':
            return ['cpu.df = 1;'], False
        if m == 'cli':
            return ['cpu.ifl = 0;'], False
        if m == 'sti':
            return ['cpu.ifl = 1; cpu.irq_inhibit = 1;'], False
        if m == 'lahf':
            return ['cpu.ah = (uint8_t)get_flags();'], False
        if m == 'sahf':
            return ['set_flags((uint16_t)((get_flags() & 0xFF00) | cpu.ah));'], False
        if m == 'nop':
            return [], False
        if m in ('xlatb', 'xlat'):
            seg = self.override(ins) or 'cpu.ds'
            return ['cpu.al = rb(%s, (uint16_t)(cpu.bx + cpu.al));' % seg], False
        if m == 'in':
            port = self.read(ops[1], ins, 16)
            return [self.write(op0, ins, 'port_in%s(%s)' % (sfx, port))], False
        if m == 'out':
            port = self.read(op0, ins, 16)
            sz = ops[1].size * 8
            return ['port_out%s(%s, %s);' % ('8' if sz == 8 else '16', port, self.read(ops[1], ins))], False
        if m in ('movsb', 'movsw', 'stosb', 'stosw', 'lodsb', 'lodsw', 'cmpsb', 'cmpsw', 'scasb', 'scasw'):
            src_seg = self.override(ins) or 'cpu.ds'
            mode = 'REPNE' if repne else ('REP' if rep else 'ONCE')
            return ['str_%s(%s, %s);' % (m, mode, src_seg)], False
        if m == 'cbw':
            return ['cpu.ax = (uint16_t)(int16_t)(int8_t)cpu.al;'], False
        if m == 'cwd':
            return ['cpu.dx = (cpu.ax & 0x8000) ? 0xFFFF : 0;'], False
        if m == 'aam':
            return ['f_aam(%s);' % (self.read(op0, ins) if ops else '10')], False
        if m == 'aad':
            return ['f_aad(%s);' % (self.read(op0, ins) if ops else '10')], False
        if m in ('daa', 'das', 'aaa', 'aas'):
            return ['f_%s();' % m], False
        if m == 'enter':
            return ['f_enter(%s, %s);' % (self.read(op0, ins), self.read(ops[1], ins))], False
        if m == 'leave':
            return ['cpu.sp = cpu.bp; cpu.bp = pop16();'], False
        # ---- control flow ---------------------------------------------------------
        if m in COND:
            t = op0.imm & 0xFFFF
            return ['cpu.ip = %s ? 0x%04X : 0x%04X;' % (COND[m], t, nxt)], True
        if m == 'jcxz':
            return ['cpu.ip = cpu.cx == 0 ? 0x%04X : 0x%04X;' % (op0.imm & 0xFFFF, nxt)], True
        if m in ('loop', 'loope', 'loopne'):
            extra = {'loop': '', 'loope': ' && cpu.zf', 'loopne': ' && !cpu.zf'}[m]
            if op0.imm & 0xFFFF == ins.address:     # `loop $`: a delay loop (see rt_delay_cost)
                return ['cpu.cx--; cpu.icount += rt_delay_cost;',
                        'cpu.ip = (cpu.cx != 0%s) ? 0x%04X : 0x%04X;' % (extra, op0.imm & 0xFFFF, nxt)], True
            return ['cpu.cx--;', 'cpu.ip = (cpu.cx != 0%s) ? 0x%04X : 0x%04X;' % (extra, op0.imm & 0xFFFF, nxt)], True
        if m == 'jmp':
            if op0.type == X86_OP_IMM:
                return ['cpu.ip = 0x%04X;' % (op0.imm & 0xFFFF)], True
            return ['cpu.ip = %s;' % self.read(op0, ins, 16)], True
        if m == 'ljmp':
            if len(ops) == 2:
                return ['cpu.cs = 0x%04X; cpu.ip = 0x%04X;' % (op0.imm & 0xFFFF, ops[1].imm & 0xFFFF)], True
            seg, off = self.ea(op0.mem, ins)
            return ['{ uint16_t o = %s; uint16_t s = %s;' % (off, seg),
                    'cpu.ip = rw(s, o); cpu.cs = rw(s, (uint16_t)(o + 2)); }'], True
        if m == 'call':
            if op0.type == X86_OP_IMM:
                return ['push16(0x%04X); cpu.ip = 0x%04X;' % (nxt, op0.imm & 0xFFFF)], True
            return ['{ uint16_t t = %s; push16(0x%04X); cpu.ip = t; }' % (self.read(op0, ins, 16), nxt)], True
        if m == 'lcall':
            if len(ops) == 2:
                return ['push16(0x%04X); push16(0x%04X); cpu.cs = 0x%04X; cpu.ip = 0x%04X;'
                        % (self.seg, nxt, op0.imm & 0xFFFF, ops[1].imm & 0xFFFF)], True
            seg, off = self.ea(op0.mem, ins)
            return ['{ uint16_t o = %s; uint16_t s = %s;' % (off, seg),
                    'uint16_t ti = rw(s, o), ts = rw(s, (uint16_t)(o + 2));',
                    'push16(0x%04X); push16(0x%04X); cpu.cs = ts; cpu.ip = ti; }' % (self.seg, nxt)], True
        if m == 'ret':
            n = op0.imm if ops else 0
            return ['cpu.ip = pop16();' + (' cpu.sp += %d;' % n if n else '')], True
        if m == 'retf':
            n = op0.imm if ops else 0
            return ['cpu.ip = pop16(); cpu.cs = pop16();' + (' cpu.sp += %d;' % n if n else '')], True
        if m == 'iret':
            return ['cpu.ip = pop16(); cpu.cs = pop16(); set_flags(pop16());'], True
        if m == 'int':
            return ['cpu.ip = 0x%04X; do_int(0x%02X);' % (nxt, op0.imm & 0xFF)], True
        if m == 'into':
            return ['cpu.ip = 0x%04X; if (cpu.of) do_int(4);' % nxt], True
        if m == 'hlt':
            return ['cpu.ip = 0x%04X; do_hlt();' % nxt], True
        raise Unsupported('%s %s (%s)' % (m, ins.op_str, ins.bytes.hex()))


# Code loaded at run time into buffers inside the image, per program: (name, file in
# the ARMOUR archive, Ghidra segment of the buffer). Each is lifted separately; the
# runtime picks the table whose signature matches the bytes currently in the buffer.
SOUND_DRIVERS = [('adlib', 'ADLIB.ENC'), ('blaster', 'BLASTER.ENC'), ('proaudio', 'PROAUDIO.ENC'),
                 ('roland', 'ROLAND.ENC')]
OVERLAYS = {
    'armour': [('vga256', '256.ENC', 0x4E15), ('ega', 'EGA.ENC', 0x4E15)]      # video drivers
              + [(n, f, 0x20A8) for n, f in SOUND_DRIVERS],
    'film': [(n, f, 0x152F) for n, f in SOUND_DRIVERS],     # FILM loads them to 0D2F (FILM.md)
}
SIG_LEN = 8                     # entry code only: drivers keep variables from offset 8


def driver_seeds(code):
    """Returns (entry points, jump table guesses). The entry points are offset 0 plus
    the near offsets of a video driver's function table (the init routine returns
    SI = table, CX = its size in bytes), or a sound driver's `call x / retf` stubs."""
    from capstone import Cs, CS_ARCH_X86, CS_MODE_16
    seeds = {0}
    k = 0
    while code[k] == 0xE8 and code[k + 3] == 0xCB:
        seeds.add(k)
        k += 4
    si = cx = None
    for ins in Cs(CS_ARCH_X86, CS_MODE_16).disasm(code[:0x40], 0):
        if ins.mnemonic == 'mov' and ins.op_str.startswith('si, '):
            si = int(ins.op_str[4:], 16)
        elif ins.mnemonic == 'mov' and ins.op_str.startswith('cx, '):
            cx = int(ins.op_str[4:], 16)
        elif ins.mnemonic == 'retf':
            break
    if si is not None and cx:
        for i in range(si, si + cx, 2):
            seeds.add(int.from_bytes(code[i:i + 2], 'little'))
    # Jump tables (`jmp word ptr [si]`): runs of at least four words that all point
    # into the driver. A false positive only adds a block that never runs.
    guesses = set()
    for start in (0, 1):
        run = []
        for i in range(start, len(code) - 1, 2):
            w = int.from_bytes(code[i:i + 2], 'little')
            if 0x10 <= w < len(code):
                run.append(w)
                continue
            if len(run) >= 4:
                guesses.update(run)
            run = []
        if len(run) >= 4:
            guesses.update(run)
    return seeds, guesses - seeds


def lift_overlays(root, coverage, program):
    """Returns ([(name, base_lin, size, sig, blocks, patched)], [(start, end) linear ranges])."""
    out = []
    ranges = []
    for name, fname, gseg in OVERLAYS.get(program, []):
        seg = (gseg - discover.GHIDRA_DELTA) & 0xFFFF
        code = open(os.path.join(root, 'build', 'data', 'armour', fname), 'rb').read()
        oimg = discover.Image(os.path.join(root, 'build', 'unpacked', 'dosbox', program.upper()))
        base = (seg << 4) - oimg.base
        oimg.image[base:base + len(code)] = code
        entries, guesses = driver_seeds(code)
        seeds = [(seg, o) for o in entries]
        for s, o, raw in coverage:
            rel = (s << 4) + o - (seg << 4)
            if 0 <= rel < len(code) and raw is not None and code[rel:rel + len(raw)] == raw:
                seeds.append((s, o))

        def inside(blocks):
            return {k: v for k, v in blocks.items() if 0 <= (k[0] << 4) + k[1] - (seg << 4) < len(code)}
        # self-modification is taken only from code known to be real, so a junk
        # block decoded from a wrong guess can't mark real instructions as patched
        trusted = inside(discover.discover(oimg, seeds, log=lambda m: None, tables=False))
        blocks = inside(discover.discover(oimg, seeds + [(seg, o) for o in guesses], log=lambda m: None))
        out.append((name, seg << 4, len(code), code[:SIG_LEN], blocks, code_patches(trusted)))
        ranges.append((seg << 4, (seg << 4) + len(code)))
    return out, ranges


def code_patches(trusted, blocks=None):
    """Linear addresses of code bytes the program writes through CS:[constant]
    (self-modifying immediates in the renderer's inner loops). Writers in trusted (found
    without jump tables) may patch any byte of any discovered instruction. Code reached
    only through a jump table (ARMOUR's VGA line drawer at 0800:83A0, whose caller and
    own setup at 83EB write its slope and colours) is in blocks; a writer there may only
    patch an immediate operand, since a block decoded from data could otherwise mark
    real opcodes as rewritten."""
    blocks = blocks or {}
    insns = {}
    for (seg, off), body in list(trusted.items()) + list(blocks.items()):
        for ins in body:
            insns[(seg << 4) + ins.address] = ins
    code, imm = set(), set()
    for lin, ins in insns.items():
        code.update(range(lin, lin + ins.size))
        if ins.imm_size:
            imm.update(range(lin + ins.imm_offset, lin + ins.imm_offset + ins.imm_size))

    def targets(source):
        for (seg, off), body in source.items():
            for ins in body:
                if not ins.operands or ins.mnemonic in ('cmp', 'test', 'push', 'jmp', 'call', 'ljmp', 'lcall'):
                    continue
                op = ins.operands[0]
                if op.type == X86_OP_MEM and op.mem.segment == X86_REG_CS and op.mem.base == X86_REG_INVALID \
                        and op.mem.index == X86_REG_INVALID:
                    lin = (seg << 4) + (op.mem.disp & 0xFFFF)
                    yield from range(lin, lin + op.size)
    patched = {a for a in targets(trusted) if a in code}
    patched |= {a for a in targets(blocks) if a in imm}
    return frozenset(patched)


def emit(blocks, out, program, overlays=(), patched=frozenset()):
    failures = []
    body = []
    names = lift_blocks(blocks, 'b', body, failures, patched, VARIANTS.get(program))
    tables = [(oname, base, size, sig, lift_blocks(oblocks, 'o_' + oname, body, failures, opatched))
              for oname, base, size, sig, oblocks, opatched in overlays]
    write_c(out, program, body, names, tables)
    return failures


# Instructions the program rewrites as a whole through a register (which code_patches
# cannot see), with the other encodings they take: run-time segment, offset -> the
# alternatives' bytes. Each is lifted in every form, chosen by the bytes in memory.
# ARMOUR's EGA line drawer (0800:8423) sets each colour plane's write at 0800:84B8 to
# `and es:[di+n], ah` (clear) or `or es:[di+n], al` (set) through cs:[bp+1/4/9/0Eh].
EGA_LINE_PLANES = (('260805', 0), ('260885401F', 3), ('260885803E', 8), ('260885C05D', 13))
VARIANTS = {
    'armour': {(0x0800, loop + at): [alt] for loop in (0x846E, 0x84A3) for alt, at in EGA_LINE_PLANES},
}


def lift_variants(lf, ins, alts):
    """`ins` in each of its encodings, chosen by the code bytes in memory at run time."""
    from capstone import Cs, CS_ARCH_X86, CS_MODE_16
    md = Cs(CS_ARCH_X86, CS_MODE_16)
    md.detail = True
    lin = (lf.seg << 4) + ins.address
    out = []
    for alt in alts:
        code = bytes.fromhex(alt)
        if len(code) != ins.size:
            raise Unsupported('variant of another length')
        a = next(md.disasm(code, ins.address))
        stmts, ended = lf.lift(a)
        if ended:
            raise Unsupported('variant ends the block')
        test = ' && '.join('mem[0x%05X] == 0x%02X' % (lin + i, b) for i, b in enumerate(code))
        out.append('%sif (%s) { /* %s %s */' % ('} else ' if out else '', test, a.mnemonic, a.op_str))
        out += ['    ' + s for s in stmts]
    stmts, ended = lf.lift(ins)
    out.append('} else {')
    out += ['    ' + s for s in stmts]
    out.append('}')
    return out, ended


def lift_blocks(blocks, prefix, body, failures, patched=frozenset(), variants=None):
    names = {}
    for (seg, off), insns in sorted(blocks.items()):
        name = '%s_%04X_%04X' % (prefix, seg, off)
        names[(seg, off)] = name
        lf = Lifter(seg, patched)
        lines = ['static void %s(void)' % name, '{']
        ended = False
        for ins in insns:
            lines.append('    /* %04X:%04X  %-6s %s */' % (seg, ins.address, ins.mnemonic, ins.op_str))
            try:
                alts = (variants or {}).get((seg, ins.address))
                stmts, ended = lift_variants(lf, ins, alts) if alts else lf.lift(ins)
            except (Unsupported, KeyError, IndexError) as e:
                failures.append('%04X:%04X %s' % (seg, ins.address, e))
                stmts, ended = ['cpu.ip = 0x%04X; rt_unsupported(%d);' % (ins.address, len(failures)), ], True
            lines += ['    ' + s for s in stmts]
            if ended:
                break
        if not ended:
            last = insns[-1]
            lines.append('    cpu.ip = 0x%04X;' % ((last.address + last.size) & 0xFFFF))
        lines.append('    cpu.icount += %d;' % len(insns))
        lines.append('}')
        body.append('\n'.join(lines))
    return names


def write_c(out, program, body, names, tables):
    """Writes the block functions and `const Program recomp_program_<program>`."""
    with open(out, 'w', encoding='utf-8', newline='\n') as f:
        f.write('/* Generated by tools/recomp/lift.py from the original %s executable. Do not edit. */\n'
                % program.upper())
        f.write('#include "rt.h"\n\n')
        f.write('\n\n'.join(body))
        f.write('\n\nstatic const BlockEntry blocks[] = {\n')
        for (seg, off), name in sorted(names.items()):
            f.write('    { 0x%04X%04Xu, %s },\n' % (seg, off, name))
        if not names:
            f.write('    { 0, 0 },\n')
        f.write('};\n')
        for oname, base, size, sig, onames in tables:
            f.write('\nstatic const BlockEntry overlay_%s[] = {\n' % oname)
            for (seg, off), name in sorted(onames.items()):
                f.write('    { 0x%04X%04Xu, %s },\n' % (seg, off, name))
            f.write('};\n')
        f.write('\nstatic const Overlay overlays[] = {\n')
        for oname, base, size, sig, onames in tables:
            f.write('    { "%s", 0x%05Xu, 0x%04Xu, { %s }, overlay_%s, %d },\n'
                    % (oname, base, size, ', '.join('0x%02X' % b for b in sig), oname, len(onames)))
        if not tables:
            f.write('    { 0 },\n')
        f.write('};\n\nconst Program recomp_program_%s = { "%s", blocks, %d, overlays, %d };\n'
                % (program, program.upper(), len(names), len(tables)))


def main():
    """lift.py [--program armour|film|psyg] <out.c> [coverage files...]

    ARMOUR is seeded from its entry, Ghidra's functions and coverage, the other
    programs from their entry and coverage; ARMOUR and FILM get the driver overlays."""
    args = sys.argv[1:]
    program = 'armour'
    if args[:1] == ['--program']:
        program, args = args[1].lower(), args[2:]
    root = os.path.dirname(os.path.dirname(HERE))
    out = args[0] if args else os.path.join(root, 'build', 'recomp', '%s_blocks.c' % program)
    os.makedirs(os.path.dirname(out) or '.', exist_ok=True)
    img = discover.Image(os.path.join(root, 'build', 'unpacked', 'dosbox', program.upper()))
    seeds = [img.entry]
    asm = os.path.join(root, 'build', 'export', '%s.asm' % program.upper())
    if os.path.exists(asm):
        seeds += discover.ghidra_seeds(asm)
    coverage = []
    for cov in args[1:]:
        coverage += discover.coverage_entries(cov)
    # the overlays take the coverage that matches their own bytes
    overlays, excluded = lift_overlays(root, coverage, program)
    # coverage records the code bytes: keep entries that match this program's image
    coverage = [(s, o, raw) for s, o, raw in coverage if img.contains(s, o)
                and (raw is None or bytes(img.code(s, o, len(raw))) == raw or program == 'armour')]

    def static(seg, off):
        lin = (seg << 4) + off
        return not any(a <= lin < b for a, b in excluded)
    seeds += [(s, o) for s, o, raw in coverage]
    blocks = discover.discover(img, [s for s in seeds if static(*s)], log=lambda s: None)
    blocks = {k: v for k, v in blocks.items() if static(*k)}
    trusted = discover.discover(img, [s for s in seeds if static(*s)], log=lambda s: None, tables=False)
    failures = emit(blocks, out, program, overlays,
                    code_patches({k: v for k, v in trusted.items() if static(*k)}, blocks))
    for oname, base, size, sig, ob, patched in overlays:
        print('overlay %s: %d blocks' % (oname, len(ob)))
    print('%d blocks -> %s, %d unsupported instructions' % (len(blocks), out, len(failures)))
    for f in failures[:40]:
        print('  ', f)


if __name__ == '__main__':
    main()
