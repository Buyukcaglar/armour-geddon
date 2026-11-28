"""Minimal PC/DOS emulator for running the original Armour-Geddon code.

Built on unicorn (CPU) with Python implementations of just enough DOS (INT 21h),
BIOS (INT 10h/16h/1Ah), PIT/PIC timer interrupts, keyboard and a VGA (4 planes,
latches, write modes 0-3, DAC, CRTC start address) to run the game and capture
what it draws. It exists to establish ground truth (palettes, screen layouts,
memory state) and, later, to test decompiled C functions against the originals.

Programs are loaded the way DOS would load them (PSP at 0x07F0, image at
0x0800). Ghidra loads the image at 0x1000; use PC.seg() to convert a Ghidra
segment to the run-time one (runtime = ghidra - 0x0800).
"""
import os
import re
import struct

from unicorn import (Uc, UcError, UC_ARCH_X86, UC_MODE_16, UC_HOOK_INTR, UC_HOOK_INSN,
                     UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_HOOK_BLOCK,
                     UC_HOOK_CODE)
from unicorn.x86_const import (UC_X86_INS_IN, UC_X86_INS_OUT, UC_X86_REG_AX, UC_X86_REG_BX,
                               UC_X86_REG_CX, UC_X86_REG_DX, UC_X86_REG_SI, UC_X86_REG_DI,
                               UC_X86_REG_BP, UC_X86_REG_SP, UC_X86_REG_CS, UC_X86_REG_DS,
                               UC_X86_REG_ES, UC_X86_REG_SS, UC_X86_REG_IP, UC_X86_REG_FLAGS)

CF, ZF, IF = 0x0001, 0x0040, 0x0200
PSP_SEG = 0x07F0       # like DOS 5/6 with DOS=HIGH; image at 0x0800
GHIDRA_SEG = 0x1000    # load segment used by the Ghidra project
MEM_TOP = 0xA000
PIT_HZ = 1193182


def alloc_plan():
    """ARMOUR's memory blocks sized for both graphics modes, as the native build uses
    them (src/game/alloc_plan.c, from tools/alloc_plan.py)."""
    c = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'src', 'game', 'alloc_plan.c')
    try:
        return [int(x, 16) for x in re.findall(r'0x([0-9A-F]{4}),', open(c).read())]
    except OSError:
        return []


class Exit(Exception):
    pass


SCAN_ASCII = {0x01: 0x1B, 0x0E: 0x08, 0x1C: 0x0D, 0x39: 0x20, 0x0B: ord('0')}
SCAN_ASCII.update({0x02 + i: ord('1') + i for i in range(9)})
SCAN_ASCII.update({sc: ord(ch) for row, first in (('qwertyuiop', 0x10), ('asdfghjkl', 0x1E),
                                                   ('zxcvbnm', 0x2C)) for sc, ch in enumerate(row, first)})


def default_vga_palette():
    """The 256 colour palette the VGA BIOS loads on a mode set (6-bit values)."""
    pal = [(0, 0, 0), (0, 0, 42), (0, 42, 0), (0, 42, 42), (42, 0, 0), (42, 0, 42), (42, 21, 0),
           (42, 42, 42), (21, 21, 21), (21, 21, 63), (21, 63, 21), (21, 63, 63), (63, 21, 21),
           (63, 21, 63), (63, 63, 21), (63, 63, 63)]
    pal += [(g, g, g) for g in (0, 5, 8, 11, 14, 17, 20, 24, 28, 32, 36, 40, 45, 50, 56, 63)]
    hue = [(0, 0, 4), (1, 0, 4), (2, 0, 4), (3, 0, 4), (4, 0, 4), (4, 0, 3), (4, 0, 2), (4, 0, 1),
           (4, 0, 0), (4, 1, 0), (4, 2, 0), (4, 3, 0), (4, 4, 0), (3, 4, 0), (2, 4, 0), (1, 4, 0),
           (0, 4, 0), (0, 4, 1), (0, 4, 2), (0, 4, 3), (0, 4, 4), (0, 3, 4), (0, 2, 4), (0, 1, 4)]
    for lv in ((0, 16, 31, 47, 63), (31, 39, 47, 55, 63), (45, 49, 54, 58, 63),
               (0, 7, 14, 21, 28), (14, 17, 21, 24, 28), (20, 22, 24, 26, 28),
               (0, 4, 8, 12, 16), (8, 10, 12, 14, 16), (11, 12, 13, 15, 16)):
        pal += [(lv[r], lv[g], lv[b]) for r, g, b in hue]
    pal += [(0, 0, 0)] * 8
    return bytes(c for rgb in pal for c in rgb)


class VGA:
    def __init__(self):
        self.planes = [bytearray(0x10000) for _ in range(4)]
        self.latch = [0, 0, 0, 0]
        self.seq = bytearray(8)
        self.gc = bytearray(9)
        self.crtc = bytearray(0x19)
        self.seq[2] = 0x0F
        self.seq[4] = 0x0E
        self.gc[8] = 0xFF
        self.seq_i = self.gc_i = self.crtc_i = 0
        self.dac = bytearray(768)
        self.dac_w = self.dac_r = 0
        self.mode = 3
        self.crtc[0x13] = 40
        self.status = 0

    @property
    def chain4(self):
        return bool(self.seq[4] & 0x08)

    def set_mode(self, mode):
        self.mode = mode & 0x7F
        for p in self.planes:
            p[:] = bytes(0x10000)
        self.crtc[0x0C] = self.crtc[0x0D] = 0
        if self.mode == 0x13:
            self.seq[4] = 0x0E
            self.crtc[0x13] = 40
        elif self.mode == 0x0D:
            self.seq[4] = 0x06
            self.crtc[0x13] = 20
        self.seq[2] = 0x0F
        self.gc[:] = bytes(9)
        self.gc[8] = 0xFF
        if not mode & 0x80:
            self.dac[:] = default_vga_palette()

    # memory access, offset within the A000 segment
    def read(self, off):
        if self.chain4:
            return self.planes[off & 3][off >> 2]
        for i in range(4):
            self.latch[i] = self.planes[i][off]
        if self.gc[5] & 0x08:  # read mode 1: colour compare
            cc, dc = self.gc[2], self.gc[7]
            r = 0xFF
            for i in range(4):
                if dc & (1 << i):
                    r &= ~(self.latch[i] ^ (0xFF if cc & (1 << i) else 0)) & 0xFF
            return r
        return self.latch[self.gc[4] & 3]

    def write(self, off, val):
        if self.chain4:
            if self.seq[2] & (1 << (off & 3)):
                self.planes[off & 3][off >> 2] = val
            return
        mask = self.seq[2]
        wm = self.gc[5] & 3
        if wm == 1:
            for i in range(4):
                if mask & (1 << i):
                    self.planes[i][off] = self.latch[i]
            return
        rot = self.gc[3] & 7
        fn = (self.gc[3] >> 3) & 3
        bitmask = self.gc[8]
        if wm == 0:
            val = ((val >> rot) | (val << (8 - rot))) & 0xFF
        elif wm == 3:
            val = ((val >> rot) | (val << (8 - rot))) & 0xFF
            bitmask &= val
        for i in range(4):
            if not mask & (1 << i):
                continue
            if wm == 0:
                d = (0xFF if self.gc[0] & (1 << i) else 0) if self.gc[1] & (1 << i) else val
            elif wm == 2:
                d = 0xFF if val & (1 << i) else 0
            else:
                d = 0xFF if self.gc[0] & (1 << i) else 0
            l = self.latch[i]
            if fn == 1:
                d &= l
            elif fn == 2:
                d |= l
            elif fn == 3:
                d ^= l
            self.planes[i][off] = (d & bitmask) | (l & ~bitmask & 0xFF)

    def start(self):
        return self.crtc[0x0C] << 8 | self.crtc[0x0D]

    def frame(self, width=320, height=200):
        """Returns (width, height, chunky pixels, 768 byte 6-bit palette)."""
        out = bytearray(width * height)
        start = self.start()
        stride = self.crtc[0x13] * 2
        if self.mode == 0x13 and self.chain4:
            for y in range(height):
                for x in range(width):
                    a = y * width + x
                    out[y * width + x] = self.planes[a & 3][a >> 2]
        elif self.mode == 0x13:  # unchained 256 colour (mode X/Y)
            for y in range(height):
                row = start + y * stride
                for x in range(width):
                    out[y * width + x] = self.planes[x & 3][(row + (x >> 2)) & 0xFFFF]
        else:  # 16 colour planar (0x0D/0x10/0x12)
            for y in range(height):
                row = start + y * stride
                for x in range(width):
                    a = (row + (x >> 3)) & 0xFFFF
                    bit = 0x80 >> (x & 7)
                    out[y * width + x] = sum(1 << i for i in range(4) if self.planes[i][a] & bit)
        return width, height, bytes(out), bytes(self.dac)

    def port_out(self, port, val):
        if port == 0x3C4:
            self.seq_i = val
        elif port == 0x3C5:
            if self.seq_i < 8:
                self.seq[self.seq_i] = val
        elif port == 0x3CE:
            self.gc_i = val
        elif port == 0x3CF:
            if self.gc_i < 9:
                self.gc[self.gc_i] = val
        elif port in (0x3D4, 0x3B4):
            self.crtc_i = val
        elif port in (0x3D5, 0x3B5):
            if self.crtc_i < len(self.crtc):
                self.crtc[self.crtc_i] = val
        elif port == 0x3C8:
            self.dac_w = val * 3
        elif port == 0x3C7:
            self.dac_r = val * 3
        elif port == 0x3C9:
            self.dac[self.dac_w % 768] = val & 0x3F
            self.dac_w += 1

    def port_in(self, port):
        if port == 0x3DA:
            self.status ^= 0x09  # toggle retrace + display enable
            return self.status
        if port == 0x3C9:
            v = self.dac[self.dac_r % 768]
            self.dac_r += 1
            return v
        if port == 0x3C8:  # DAC write index (VGA detection in PSYG and 256.ENC)
            return (self.dac_w // 3) & 0xFF
        if port == 0x3C5:
            return self.seq[self.seq_i] if self.seq_i < 8 else 0
        if port == 0x3CF:
            return self.gc[self.gc_i] if self.gc_i < 9 else 0
        if port in (0x3D5, 0x3B5):
            return self.crtc[self.crtc_i] if self.crtc_i < len(self.crtc) else 0
        if port == 0x3CC:
            return 0x63
        return 0xFF


class PC:
    def __init__(self, root, log=print):
        self.root = root            # directory used as the DOS current directory
        self.log = log
        self.uc = Uc(UC_ARCH_X86, UC_MODE_16)
        self.uc.mem_map(0, 0x110000)
        self.vga = VGA()
        self.files = {}
        self.blocks = {}            # segment -> paragraphs
        self.dta = (PSP_SEG, 0x80)
        self.keys = []              # pending scancodes (make/break)
        self.bios_keys = []         # BIOS keyboard buffer: (scan, ascii)
        self.ems_enabled = True
        self.ems_handles = {}       # handle -> list of 16 KB logical pages
        self.ems_map = {}           # physical page -> (handle, logical page) or None
        self.port60 = 0
        self.ticks = 0
        self.pit_div = 0x10000
        self.insns = 0
        self.unknown = set()
        self.trace_ints = False
        self.exit_code = None
        # IVT pointing at one stub per vector at F000:n*4 (IRET + padding). Executing
        # a stub (programs far-call or chain to the previous handler) runs the
        # Python handler via a code hook, see _stub.
        for i in range(256):
            self.uc.mem_write(i * 4, struct.pack('<HH', i * 4, 0xF000))
        self.uc.mem_write(0xF0000, b'\xCF\x90\x90\x90' * 256)
        self.in_stub = False
        self.uc.hook_add(UC_HOOK_CODE, self._stub, None, 0xF0000, 0xF03FF)
        self.uc.mem_write(0x410, struct.pack('<H', 0x0021))  # equipment: colour
        self.uc.mem_write(0x449, b'\x03')
        self.uc.mem_write(0x44A, struct.pack('<H', 80))      # columns
        self.uc.mem_write(0x463, struct.pack('<H', 0x3D4))   # CRTC base port
        self.uc.mem_write(0x484, b'\x18')                     # rows - 1
        self.uc.mem_write(0x487, b'\x60')                     # EGA/VGA info
        self.uc.mem_write(0x489, b'\x11')                     # VGA mode set options
        self.uc.hook_add(UC_HOOK_INTR, self._intr)
        self.uc.hook_add(UC_HOOK_INSN, self._in, None, 1, 0, UC_X86_INS_IN)
        self.uc.hook_add(UC_HOOK_INSN, self._out, None, 1, 0, UC_X86_INS_OUT)
        self.uc.hook_add(UC_HOOK_MEM_READ, self._vread, None, 0xA0000, 0xAFFFF)
        self.uc.hook_add(UC_HOOK_MEM_WRITE, self._vwrite, None, 0xA0000, 0xAFFFF)

    @staticmethod
    def seg(ghidra_seg):
        """Ghidra segment -> run-time segment."""
        return (ghidra_seg - GHIDRA_SEG + PSP_SEG + 0x10) & 0xFFFF

    # ---- registers -----------------------------------------------------
    def r(self, reg):
        return self.uc.reg_read(reg)

    def w(self, reg, v):
        self.uc.reg_write(reg, v & 0xFFFF)

    def flag(self, mask, on):
        f = self.r(UC_X86_REG_FLAGS)
        self.w(UC_X86_REG_FLAGS, (f | mask) if on else (f & ~mask))

    def mem(self, seg, off, n):
        return bytes(self.uc.mem_read((seg << 4) + off, n))

    def asciiz(self, seg, off):
        s = b''
        while True:
            c = self.mem(seg, off + len(s), 1)
            if c == b'\0' or len(s) > 128:
                return s.decode('latin1')
            s += c

    # ---- loading ---------------------------------------------------------
    def load_exe(self, path, tail=b''):
        d = open(path, 'rb').read()
        last, pages, nrel, hdr, minalloc, maxalloc, ss, sp, _c, ip, cs, reloff = \
            struct.unpack_from('<12H', d, 2)
        size = pages * 512 - ((512 - last) if last else 0)
        image = bytearray(d[hdr * 16:size])
        load = PSP_SEG + 0x10
        for i in range(nrel):
            off, seg = struct.unpack_from('<HH', d, reloff + 4 * i)
            p = seg * 16 + off
            struct.pack_into('<H', image, p, (struct.unpack_from('<H', image, p)[0] + load) & 0xFFFF)
        self.uc.mem_write(load * 16, bytes(image))
        psp = bytearray(256)
        psp[0:2] = b'\xCD\x20'
        struct.pack_into('<H', psp, 2, MEM_TOP)
        psp[0x80] = len(tail)
        psp[0x81:0x81 + len(tail) + 1] = tail + b'\r'
        self.uc.mem_write(PSP_SEG * 16, bytes(psp))
        self.blocks = {PSP_SEG: MEM_TOP - PSP_SEG}
        self.reserve = {}       # segment -> paragraphs kept at least (allocation plan)
        self.plan = alloc_plan() if os.path.basename(path).upper().startswith('ARMOUR') else []
        self.dta = (PSP_SEG, 0x80)
        for reg, v in ((UC_X86_REG_DS, PSP_SEG), (UC_X86_REG_ES, PSP_SEG), (UC_X86_REG_SS, ss + load),
                       (UC_X86_REG_SP, sp), (UC_X86_REG_CS, cs + load), (UC_X86_REG_IP, ip)):
            self.w(reg, v)

    # ---- execution -----------------------------------------------------------
    def run(self, insns, slice_=20000, on_slice=None):
        """Runs up to `insns` instructions, delivering timer/keyboard IRQs between slices."""
        done = 0
        per_tick = max(2000, slice_)
        while done < insns:
            cs, ip = self.r(UC_X86_REG_CS), self.r(UC_X86_REG_IP)
            try:
                self.uc.emu_start((cs << 4) + ip, 0xFFFFFFFF, count=slice_)
            except UcError as e:
                cs, ip = self.r(UC_X86_REG_CS), self.r(UC_X86_REG_IP)
                raise RuntimeError('CPU error %s at %04X:%04X' % (e, cs, ip))
            done += slice_
            self.insns += slice_
            if self.insns % 10_000_000 < slice_:
                self.uc.ctl_flush_tb()   # works around unicorn TB cache exhaustion
            if self.exit_code is not None:
                raise Exit(self.exit_code)
            self.ticks += 1
            if on_slice and on_slice(self):
                break
            if self.r(UC_X86_REG_FLAGS) & IF:
                if self.keys:
                    self.port60 = self.keys.pop(0)
                    self._irq(9)
                else:
                    self._irq(8)

    def _irq(self, vec):
        seg_off = struct.unpack('<HH', self.mem(0, vec * 4, 4))
        if (seg_off[1], seg_off[0]) == (0xF000, vec * 4):
            if vec == 8:  # BIOS tick counter
                t = struct.unpack('<I', self.mem(0x40, 0x6C, 4))[0] + 1
                self.uc.mem_write(0x46C, struct.pack('<I', t))
            elif vec == 9 and not self.port60 & 0x80:  # BIOS keyboard buffer
                self.bios_keys.append((self.port60, SCAN_ASCII.get(self.port60, 0)))
            return
        sp = (self.r(UC_X86_REG_SP) - 6) & 0xFFFF
        ss = self.r(UC_X86_REG_SS)
        self.uc.mem_write((ss << 4) + sp, struct.pack('<HHH', self.r(UC_X86_REG_IP), self.r(UC_X86_REG_CS),
                                                      self.r(UC_X86_REG_FLAGS)))
        self.w(UC_X86_REG_SP, sp)
        self.flag(IF, False)
        self.w(UC_X86_REG_CS, seg_off[1])
        self.w(UC_X86_REG_IP, seg_off[0])

    def press(self, scancode):
        self.keys += [scancode, scancode | 0x80]

    # ---- hooks -------------------------------------------------------------
    def _vread(self, uc, access, addr, size, value, _):
        for i in range(size):
            uc.mem_write(addr + i, bytes([self.vga.read(addr + i - 0xA0000)]))

    def _vwrite(self, uc, access, addr, size, value, _):
        for i in range(size):
            self.vga.write(addr + i - 0xA0000, (value >> (8 * i)) & 0xFF)

    def _in(self, uc, port, size, _):
        if 0x3B0 <= port <= 0x3DF:
            v = self.vga.port_in(port)
            if size == 2:
                v |= self.vga.port_in(port + 1) << 8
            return v
        if port == 0x60:
            return self.port60
        if port == 0x61:            # refresh bit toggles on every read
            self.port61 = getattr(self, 'port61', 0) ^ 0x20
            return self.port61
        if port == 0x64:
            return 0x14
        if port in (0x40, 0x42):
            self.pit_latch = getattr(self, 'pit_latch', 0) - 37
            return self.pit_latch & 0xFF
        if port == 0x21:
            return 0
        self._note('in %x' % port)
        return 0xFF

    def _out(self, uc, port, size, value, _):
        if 0x3B0 <= port <= 0x3DF:
            self.vga.port_out(port, value & 0xFF)
            if size == 2:
                self.vga.port_out(port + 1, value >> 8)
            return
        if port in (0x20, 0x21, 0x43, 0x40, 0x41, 0x42, 0x61):
            return
        self._note('out %x' % port)

    def _note(self, what):
        if what not in self.unknown:
            self.unknown.add(what)
            self.log('[pcemu] unhandled %s at %04X:%04X' % (what, self.r(UC_X86_REG_CS), self.r(UC_X86_REG_IP)))

    def _stub(self, uc, addr, size, _):
        """A BIOS/DOS stub at F000:n*4 is about to execute (far call or chain)."""
        if addr & 3:
            return
        n = (addr - 0xF0000) >> 2
        if n == 8:
            t = struct.unpack('<I', self.mem(0x40, 0x6C, 4))[0] + 1
            self.uc.mem_write(0x46C, struct.pack('<I', t))
            return
        if n == 9:
            if not self.port60 & 0x80:
                self.bios_keys.append((self.port60, SCAN_ASCII.get(self.port60, 0)))
            return
        handler = getattr(self, '_int%02x' % n, None)
        if not handler:
            self._note('stub int %02x ah=%02x' % (n, self.r(UC_X86_REG_AX) >> 8))
            return
        self.in_stub = True
        handler(self.r(UC_X86_REG_AX) >> 8)
        self.in_stub = False
        # IRET restores the caller's flags: carry the result flags over
        sp_addr = (self.r(UC_X86_REG_SS) << 4) + self.r(UC_X86_REG_SP) + 4
        stacked = struct.unpack('<H', bytes(self.uc.mem_read(sp_addr, 2)))[0]
        cur = self.r(UC_X86_REG_FLAGS)
        self.uc.mem_write(sp_addr, struct.pack('<H', (stacked & ~(CF | ZF)) | (cur & (CF | ZF))))

    def _intr(self, uc, intno, _):
        # unicorn has already pushed nothing: we emulate the INT as a call into
        # Python, unless the program installed its own handler for this vector.
        ah = self.r(UC_X86_REG_AX) >> 8
        off, seg = struct.unpack('<HH', self.mem(0, intno * 4, 4))
        if (seg, off) != (0xF000, intno * 4):
            # program-installed handler: perform a real INT
            ip = self.r(UC_X86_REG_IP)
            sp = (self.r(UC_X86_REG_SP) - 6) & 0xFFFF
            self.uc.mem_write((self.r(UC_X86_REG_SS) << 4) + sp,
                              struct.pack('<HHH', ip, self.r(UC_X86_REG_CS), self.r(UC_X86_REG_FLAGS)))
            self.w(UC_X86_REG_SP, sp)
            self.flag(IF, False)
            self.w(UC_X86_REG_CS, seg)
            self.w(UC_X86_REG_IP, off)
            return
        if self.trace_ints:
            self.log('INT %02X AX=%04X BX=%04X CX=%04X DX=%04X ES=%04X at %04X:%04X' % (
                intno, self.r(UC_X86_REG_AX), self.r(UC_X86_REG_BX), self.r(UC_X86_REG_CX), self.r(UC_X86_REG_DX),
                self.r(UC_X86_REG_ES), self.r(UC_X86_REG_CS), self.r(UC_X86_REG_IP)))
        handler = getattr(self, '_int%02x' % intno, None)
        if handler:
            handler(ah)
        else:
            self._note('int %02x ah=%02x' % (intno, ah))

    # ---- DOS -------------------------------------------------------------
    def _host_path(self, name):
        name = name.replace('\\', '/').split(':')[-1].lstrip('/')
        want = os.path.join(self.root, name)
        d, base = os.path.split(want)
        if os.path.isdir(d):
            for f in os.listdir(d):
                if f.lower() == base.lower():
                    return os.path.join(d, f)
        return want

    def _ok(self, ax=None):
        if ax is not None:
            self.w(UC_X86_REG_AX, ax)
        self.flag(CF, False)

    def _err(self, code):
        self.w(UC_X86_REG_AX, code)
        self.flag(CF, True)

    def _int21(self, ah):
        R = self.r
        ds, dx = R(UC_X86_REG_DS), R(UC_X86_REG_DX)
        if ah == 0x09:
            s = b''
            o = dx
            while True:
                c = self.mem(ds, o, 1)
                if c == b'$' or len(s) > 2000:
                    break
                s += c
                o += 1
            self.log('[dos] ' + s.decode('latin1').rstrip())
        elif ah in (0x02, 0x06) and ah == 0x02:
            pass
        elif ah in (0x01, 0x07, 0x08):
            k = self._wait_key()
            if k:
                self.w(UC_X86_REG_AX, (ah << 8) | k[1])
        elif ah == 0x0B:
            self.w(UC_X86_REG_AX, (ah << 8) | 0)
        elif ah == 0x06:
            self.flag(ZF, True)
            self.w(UC_X86_REG_AX, ah << 8)
        elif ah == 0x0E:
            self.w(UC_X86_REG_AX, (ah << 8) | 3)
        elif ah == 0x19:
            self.w(UC_X86_REG_AX, (ah << 8) | 2)
        elif ah == 0x1A:
            self.dta = (ds, dx)
        elif ah == 0x2F:
            self.w(UC_X86_REG_ES, self.dta[0])
            self.w(UC_X86_REG_BX, self.dta[1])
        elif ah == 0x25:
            self.uc.mem_write((R(UC_X86_REG_AX) & 0xFF) * 4, struct.pack('<HH', dx, ds))
        elif ah == 0x35:
            off, seg = struct.unpack('<HH', self.mem(0, (R(UC_X86_REG_AX) & 0xFF) * 4, 4))
            self.w(UC_X86_REG_ES, seg)
            self.w(UC_X86_REG_BX, off)
        elif ah == 0x30:
            self.w(UC_X86_REG_AX, 0x0005)
            self.w(UC_X86_REG_BX, 0)
            self.w(UC_X86_REG_CX, 0)
        elif ah == 0x2A:
            self.w(UC_X86_REG_CX, 1993)
            self.w(UC_X86_REG_DX, 0x0101)
        elif ah == 0x2C:
            t = self.ticks
            self.w(UC_X86_REG_CX, ((t // 65520) % 24) << 8 | (t // 1092) % 60)
            self.w(UC_X86_REG_DX, ((t // 18) % 60) << 8 | (t * 5) % 100)
        elif ah in (0x3C, 0x3D):
            name = self.asciiz(ds, dx)
            path = self._host_path(name)
            if name.upper() == 'EMMXXXX0' and self.ems_enabled:
                h = self._new_handle()
                self.files[h] = 'EMS'
                return self._ok(h)
            try:
                f = open(path, 'w+b' if ah == 0x3C else ('r+b' if os.access(path, os.W_OK) else 'rb'))
            except OSError:
                self.log('[dos] open failed: %s' % name)
                return self._err(2)
            h = self._new_handle()
            self.files[h] = f
            self.log('[dos] open %s -> %d' % (name, h))
            self._ok(h)
        elif ah == 0x3E:
            f = self.files.pop(R(UC_X86_REG_BX), None)
            if hasattr(f, "close"):
                f.close()
            self._ok()
        elif ah == 0x3F:
            h, n = R(UC_X86_REG_BX), R(UC_X86_REG_CX)
            if h == 0:
                return self._ok(0)
            f = self.files.get(h)
            if not f:
                return self._err(6)
            data = f.read(n)
            self.uc.mem_write((ds << 4) + dx, data)
            self._ok(len(data))
        elif ah == 0x40:
            h, n = R(UC_X86_REG_BX), R(UC_X86_REG_CX)
            data = self.mem(ds, dx, n)
            if h in (1, 2):
                self.log('[dos] ' + data.decode('latin1').rstrip())
            elif h in self.files:
                self.files[h].write(data)
            self._ok(n)
        elif ah == 0x42:
            f = self.files.get(R(UC_X86_REG_BX))
            if not f:
                return self._err(6)
            pos = (R(UC_X86_REG_CX) << 16) | dx
            if pos & 0x80000000:
                pos -= 1 << 32
            f.seek(pos, R(UC_X86_REG_AX) & 0xFF)
            p = f.tell()
            self.w(UC_X86_REG_DX, p >> 16)
            self._ok(p & 0xFFFF)
        elif ah == 0x43:
            path = self._host_path(self.asciiz(ds, dx))
            if os.path.exists(path):
                self.w(UC_X86_REG_CX, 0x20)
                self._ok()
            else:
                self._err(2)
        elif ah == 0x44:
            al, h = R(UC_X86_REG_AX) & 0xFF, R(UC_X86_REG_BX)
            device = h < 5 or self.files.get(h) == 'EMS'
            if al == 0:
                self.w(UC_X86_REG_DX, 0x80 if device else 0)
                self._ok()
            elif al == 7:
                self._ok(0x44FF)
            else:
                self._err(1)
        elif ah == 0x48:
            self._alloc(R(UC_X86_REG_BX))
        elif ah == 0x49:
            self.blocks.pop(R(UC_X86_REG_ES), None)
            self._ok()
        elif ah == 0x4A:
            seg, want = R(UC_X86_REG_ES), R(UC_X86_REG_BX)
            limit = min([s for s in self.blocks if s > seg] + [MEM_TOP]) - seg
            if want <= limit:
                self.blocks[seg] = want
                self._ok()
            else:
                self.w(UC_X86_REG_BX, limit)
                self._err(8)
        elif ah == 0x4C:
            self.exit_code = R(UC_X86_REG_AX) & 0xFF
            self.uc.emu_stop()
        elif ah in (0x4E, 0x4F):
            self._err(18)
        else:
            self._note('int 21 ah=%02x' % ah)
            self.flag(CF, True)

    def _new_handle(self):
        """Lowest free handle, as DOS allocates them (0-4 are the standard devices)."""
        h = 5
        while h in self.files:
            h += 1
        return h

    def _alloc(self, paras):
        cur = PSP_SEG
        for seg in sorted(self.blocks):
            if seg - cur >= paras + 1 and cur > PSP_SEG:
                break
            cur = max(cur, seg + max(self.blocks[seg], self.reserve.get(seg, 0)) + 1)
        if MEM_TOP - cur >= paras:
            self.blocks[cur] = paras
            n = sum(1 for _ in self.reserve)
            self.reserve[cur] = self.plan[n] if n < len(self.plan) else 0
            return self._ok(cur)
        largest = MEM_TOP - cur
        self.w(UC_X86_REG_BX, max(0, largest))
        self._err(8)

    # ---- BIOS --------------------------------------------------------------
    def _int10(self, ah):
        al = self.r(UC_X86_REG_AX) & 0xFF
        if ah == 0x00:
            self.vga.set_mode(al)
            self.uc.mem_write(0x449, bytes([al & 0x7F]))
            self.log('[bios] video mode %02X' % al)
        elif ah == 0x0F:
            self.w(UC_X86_REG_AX, 0x2800 | self.vga.mode)
            self.w(UC_X86_REG_BX, 0)
        elif ah == 0x10 and al == 0x12:
            es, dx, bx, cx = (self.r(UC_X86_REG_ES), self.r(UC_X86_REG_DX), self.r(UC_X86_REG_BX),
                              self.r(UC_X86_REG_CX))
            self.vga.dac[bx * 3:(bx + cx) * 3] = self.mem(es, dx, cx * 3)
        elif ah == 0x1A:
            self.w(UC_X86_REG_AX, 0x001A)
            self.w(UC_X86_REG_BX, 0x0008)
        elif ah == 0x12:
            self.w(UC_X86_REG_BX, 0x0003)
            self.w(UC_X86_REG_CX, 0x0009)
        elif ah in (0x01, 0x02, 0x06, 0x09, 0x0E, 0x0B, 0x05, 0x10, 0x11):
            pass
        else:
            self._note('int 10 ah=%02x' % ah)

    def _wait_key(self):
        """Blocking BIOS/DOS key read: returns (scan, ascii) or re-executes the INT."""
        if self.bios_keys:
            return self.bios_keys.pop(0)
        if self.in_stub:            # can't block inside a far-called stub
            return (0, 0)
        self.w(UC_X86_REG_IP, self.r(UC_X86_REG_IP) - 2)
        return None

    def _int16(self, ah):
        if ah in (0x01, 0x11):
            if self.bios_keys:
                scan, asc = self.bios_keys[0]
                self.w(UC_X86_REG_AX, scan << 8 | asc)
            self.flag(ZF, not self.bios_keys)
        elif ah in (0x00, 0x10):
            k = self._wait_key()
            if k:
                self.w(UC_X86_REG_AX, k[0] << 8 | k[1])
        elif ah == 0x02:
            self.w(UC_X86_REG_AX, 0)

    def _int1a(self, ah):
        if ah == 0:
            t = struct.unpack('<I', self.mem(0x40, 0x6C, 4))[0]
            self.w(UC_X86_REG_CX, t >> 16)
            self.w(UC_X86_REG_DX, t)
            self.w(UC_X86_REG_AX, 0)

    def _int33(self, ah):
        self.w(UC_X86_REG_AX, 0)   # no mouse driver

    # ---- EMS (LIM 3.2 subset), page frame at E000 ------------------------------
    EMS_FRAME = 0xE000
    EMS_PAGES = 256                       # 4 MB

    def _int67(self, ah):
        R = self.r
        if not self.ems_enabled:
            return self.w(UC_X86_REG_AX, 0x8400)
        status = 0
        if ah == 0x40:
            pass
        elif ah == 0x41:
            self.w(UC_X86_REG_BX, self.EMS_FRAME)
        elif ah == 0x42:
            used = sum(len(p) for p in self.ems_handles.values())
            self.w(UC_X86_REG_BX, self.EMS_PAGES - used)
            self.w(UC_X86_REG_DX, self.EMS_PAGES)
        elif ah == 0x43:
            n = R(UC_X86_REG_BX)
            used = sum(len(p) for p in self.ems_handles.values())
            if n > self.EMS_PAGES - used:
                status = 0x88
            else:
                h = max(self.ems_handles, default=0) + 1
                self.ems_handles[h] = [bytearray(0x4000) for _ in range(n)]
                self.w(UC_X86_REG_DX, h)
        elif ah == 0x44:
            phys, logical, h = R(UC_X86_REG_AX) & 0xFF, R(UC_X86_REG_BX), R(UC_X86_REG_DX)
            if phys > 3 or h not in self.ems_handles or (logical != 0xFFFF and logical >= len(self.ems_handles[h])):
                status = 0x8A
            else:
                self._ems_map(phys, None if logical == 0xFFFF else (h, logical))
        elif ah == 0x45:
            h = R(UC_X86_REG_DX)
            for phys, m in list(self.ems_map.items()):
                if m and m[0] == h:
                    self._ems_map(phys, None)
            self.ems_handles.pop(h, None)
        elif ah == 0x46:
            self.w(UC_X86_REG_AX, 0x0032)
            return
        elif ah == 0x4B:
            self.w(UC_X86_REG_BX, len(self.ems_handles))
        elif ah == 0x4C:
            self.w(UC_X86_REG_BX, len(self.ems_handles.get(R(UC_X86_REG_DX), [])))
        else:
            self._note('int 67 ah=%02x' % ah)
            status = 0x84
        self.w(UC_X86_REG_AX, (status << 8) | (R(UC_X86_REG_AX) & 0xFF))

    def _ems_map(self, phys, target):
        addr = (self.EMS_FRAME << 4) + phys * 0x4000
        old = self.ems_map.get(phys)
        if old and old[0] in self.ems_handles:
            self.ems_handles[old[0]][old[1]][:] = self.uc.mem_read(addr, 0x4000)
        if target:
            self.uc.mem_write(addr, bytes(self.ems_handles[target[0]][target[1]]))
        self.ems_map[phys] = target

    def _int2f(self, ah):
        pass

    def _int15(self, ah):
        self.flag(CF, True)

    # ---- capture -----------------------------------------------------------
    # ---- coverage ------------------------------------------------------------
    def enable_coverage(self):
        """Records every executed basic block as (cs, ip) -> {code bytes}. Several byte
        variants of one address reveal code loaded or modified at run time."""
        self.coverage = {}

        def on_block(uc, addr, size, _):
            cs = uc.reg_read(UC_X86_REG_CS)
            key = (cs, (addr - (cs << 4)) & 0xFFFF)
            code = bytes(uc.mem_read(addr, size))
            v = self.coverage.get(key)
            if v is None:
                self.coverage[key] = {code}
            elif code not in v:
                v.add(code)
        self.uc.hook_add(UC_HOOK_BLOCK, on_block)

    def save_coverage(self, path):
        """Writes 'SSSS:OOOO size hexbytes' lines (one per byte variant) with segments
        converted to Ghidra segments."""
        with open(path, 'w') as f:
            for (cs, ip), variants in sorted(self.coverage.items()):
                for code in sorted(variants):
                    f.write('%04X:%04X %d %s\n' % ((cs - PSP_SEG - 0x10 + GHIDRA_SEG) & 0xFFFF, ip,
                                                   len(code), code.hex()))

    def screenshot(self, path):
        from PIL import Image
        w, h, pix, pal = self.vga.frame()
        im = Image.frombytes('P', (w, h), pix)
        im.putpalette([min(255, v * 255 // 63) for v in pal])
        im.save(path)
