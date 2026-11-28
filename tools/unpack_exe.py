"""Generic DOS MZ unpacker (PKLITE, LZEXE, ...) using CPU emulation.

The packed program is loaded into an emulated real-mode machine and its
decompression stub is run until control reaches the original entry point
(detected as the first time the 3rd distinct CS value executes, i.e. after
the stub has relocated itself and finished decompressing). The decompressed
image is then dumped.

Packers are often layered (PKLITE or LZEXE on top of EXEPACK), so this is
repeated until the entry point no longer looks like a packer stub.

The program is run twice at two different load segments; words that differ
by exactly the segment delta are segment fixups, which rebuilds the
relocation table. The output is a plain, uncompressed MZ executable with any
overlay data that followed the packed image appended unchanged.

usage: unpack_exe.py <packed.exe> <out.exe>
"""
import struct
import sys

from unicorn import Uc, UcError, UC_ARCH_X86, UC_MODE_16, UC_HOOK_BLOCK, UC_HOOK_INTR
from unicorn.x86_const import (UC_X86_REG_AX, UC_X86_REG_BX, UC_X86_REG_CS, UC_X86_REG_DS,
                               UC_X86_REG_ES, UC_X86_REG_IP, UC_X86_REG_SP, UC_X86_REG_SS,
                               UC_X86_REG_FLAGS)

MEM_TOP_SEG = 0xA000  # 640 KB conventional memory


def parse_mz(data):
    (sig, last, pages, nrel, hdrpar, minalloc, maxalloc, ss, sp, _csum, ip, cs,
     reloff, _ovl) = struct.unpack_from('<2s13H', data, 0)
    if sig not in (b'MZ', b'ZM'):
        raise ValueError('not an MZ executable')
    size = pages * 512 - ((512 - last) if last else 0)
    relocs = [struct.unpack_from('<HH', data, reloff + 4 * i) for i in range(nrel)]
    return dict(image=data[hdrpar * 16:size], overlay=data[size:], minalloc=minalloc,
                maxalloc=maxalloc, ss=ss, sp=sp, ip=ip, cs=cs, relocs=relocs)


def run(mz, psp_seg, max_insns=500_000_000):
    load = psp_seg + 0x10
    uc = Uc(UC_ARCH_X86, UC_MODE_16)
    uc.mem_map(0, 0x110000)
    img = bytearray(mz['image'])
    for off, seg in mz['relocs']:
        p = seg * 16 + off
        struct.pack_into('<H', img, p, (struct.unpack_from('<H', img, p)[0] + load) & 0xFFFF)
    uc.mem_write(load * 16, bytes(img))
    psp = bytearray(256)
    psp[0:2] = b'\xcd\x20'
    struct.pack_into('<H', psp, 2, MEM_TOP_SEG)
    psp[0x80] = 0
    psp[0x81] = 0x0D
    uc.mem_write(psp_seg * 16, bytes(psp))
    for r, v in ((UC_X86_REG_DS, psp_seg), (UC_X86_REG_ES, psp_seg),
                 (UC_X86_REG_SS, mz['ss'] + load), (UC_X86_REG_SP, mz['sp'])):
        uc.reg_write(r, v)

    st = dict(cs_seen=[], oep=None, err=None)

    def on_block(uc, addr, size, _):
        cs = uc.reg_read(UC_X86_REG_CS)
        if cs not in st['cs_seen']:
            st['cs_seen'].append(cs)
            if len(st['cs_seen']) == 3:
                st['oep'] = (cs, uc.reg_read(UC_X86_REG_IP), uc.reg_read(UC_X86_REG_SS),
                             uc.reg_read(UC_X86_REG_SP))
                uc.emu_stop()

    def on_intr(uc, intno, _):
        ah = uc.reg_read(UC_X86_REG_AX) >> 8
        if intno == 0x21 and ah == 0x30:
            uc.reg_write(UC_X86_REG_AX, 0x0005)
        elif intno == 0x21 and ah == 0x4A:
            uc.reg_write(UC_X86_REG_FLAGS, uc.reg_read(UC_X86_REG_FLAGS) & ~1)
        else:
            st['err'] = 'unexpected int %02xh AH=%02xh' % (intno, ah)
            uc.emu_stop()

    uc.hook_add(UC_HOOK_BLOCK, on_block)
    uc.hook_add(UC_HOOK_INTR, on_intr)
    uc.reg_write(UC_X86_REG_CS, (mz['cs'] + load) & 0xFFFF)
    uc.reg_write(UC_X86_REG_IP, mz['ip'])
    try:
        uc.emu_start(((mz['cs'] + load) & 0xFFFF) * 16 + mz['ip'], 0xFFFFFFFF, count=max_insns)
    except UcError as e:
        st['err'] = str(e)
    if not st['oep']:
        raise RuntimeError('OEP not reached: %s (CS seen %s)' % (st['err'], st['cs_seen']))
    mem = bytes(uc.mem_read(load * 16, MEM_TOP_SEG * 16 - load * 16))
    return st['oep'], mem


def is_packed(data):
    """True when the entry point is a known packer stub (PKLITE, LZEXE, EXEPACK)."""
    mz = parse_mz(data)
    entry = mz['image'][((mz['cs'] * 16 + mz['ip']) & 0xFFFFF):][:16]
    hdr = data[:0x40]
    return (b'PKLITE' in hdr or b'LZ91' in hdr or b'LZ09' in hdr
            or entry.startswith(bytes.fromhex('8be88cc0051000'))     # EXEPACK
            or entry.startswith(bytes.fromhex('060e1f8b0e0c00')))    # EXEPACK (older)


def main(src, dst):
    data = open(src, 'rb').read()
    layer = 0
    while is_packed(data) and layer < 4:
        layer += 1
        data = unpack_once(data, '%s (layer %d)' % (src, layer))
    open(dst, 'wb').write(data)


def unpack_once(data, label):
    mz = parse_mz(data)
    psp_a, psp_b = 0x0FF0, 0x1FF0
    (cs_a, ip_a, ss_a, sp_a), mem_a = run(mz, psp_a)
    (cs_b, ip_b, ss_b, sp_b), mem_b = run(mz, psp_b)
    load_a, load_b = psp_a + 0x10, psp_b + 0x10
    delta = load_b - load_a
    assert cs_b - cs_a == delta and ip_a == ip_b and sp_a == sp_b, 'non-relocatable OEP'

    # The image ends where the two dumps stop agreeing in a way not explained
    # by fixups: stub leftovers live at addresses relative to the top of the
    # load area and so differ; trim trailing zero (BSS) bytes as well.
    n = len(mem_a) - delta * 16
    relocs = []
    end = 0
    i = 0
    while i < n:
        if mem_a[i] != mem_b[i]:
            # delta has a zero low byte, so a fixup word first differs in its
            # high byte: the word starts one byte earlier.
            w = i - 1
            wa = struct.unpack_from('<H', mem_a, w)[0]
            wb = struct.unpack_from('<H', mem_b, w)[0]
            if (wb - wa) & 0xFFFF == delta and (not relocs or relocs[-1] + 2 <= w):
                relocs.append(w)
                i += 1
                continue
            break
        i += 1
    end = i
    stub_area = end
    while end > 0 and mem_a[end - 1] == 0:
        end -= 1
    image = bytearray(mem_a[:end])
    for r in relocs:
        if r < end:
            struct.pack_into('<H', image, r, (struct.unpack_from('<H', image, r)[0] - load_a) & 0xFFFF)
    relocs = [r for r in relocs if r < end]

    hdr_size = (0x1C + 4 * len(relocs) + 15) // 16 * 16
    total = hdr_size + len(image)
    bss_par = (max(stub_area, (ss_a - load_a) * 16 + sp_a) - len(image) + 15) // 16
    hdr = struct.pack('<2s13H', b'MZ', total % 512, (total + 511) // 512, len(relocs),
                      hdr_size // 16, max(bss_par, 0), 0xFFFF, (ss_a - load_a) & 0xFFFF, sp_a,
                      0, ip_a, (cs_a - load_a) & 0xFFFF, 0x1C, 0)
    hdr += b''.join(struct.pack('<HH', r & 0xF, r >> 4) for r in relocs)
    hdr += b'\0' * (hdr_size - len(hdr))
    print('%s: entry %04X:%04X stack %04X:%04X image %d bytes, %d relocs, overlay %d bytes'
          % (label, cs_a - load_a, ip_a, ss_a - load_a, sp_a, len(image), len(relocs),
             len(mz['overlay'])))
    return hdr + bytes(image) + mz['overlay']


if __name__ == '__main__':
    main(sys.argv[1], sys.argv[2])
