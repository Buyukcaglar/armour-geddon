"""Extracts every resource of an Armour-Geddon install into build/.

  build/unpacked/dosbox/<exe> decompressed executables (PKLITE/LZEXE removed)
  build/data/armour/*        decompressed members of the archive in ARMOUR
  build/data/film/*          decompressed members of the archive in FILM
  build/png/*.png            all 256 colour (.25Z) and EGA (.ENC) pictures

usage: extract_all.py [install_dir]   (default: the retail install-dosbox)
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

import shadow_archive  # noqa: E402
import spgr  # noqa: E402
from lzss import decompress  # noqa: E402
import lzhuf  # noqa: E402
from mz import MZ  # noqa: E402

DEFAULT_INSTALL = os.path.join(ROOT, '_references', 'armour-geddon', 'dos', 'install-dosbox')

# Palette locations in the unpacked ARMOUR image (linear offsets, load segment 0).
# set_palette (0000:0735) loads PAL_VGA in 256 colour mode ([196E]=1), else
# DS:A295 (16 colour mode). Both are 6-bit VGA DAC triplets.
DATA_SEG = 0x2E15
PAL_VGA = 0x2C65 * 16 + 0x0662           # 256 entries
PAL_16 = DATA_SEG * 16 + 0xA295          # 16 entries


def game_palette(image):
    return spgr.vga_palette(image[PAL_VGA:PAL_VGA + 768])


def ega_palette(image):
    return spgr.vga_palette(image[PAL_16:PAL_16 + 48])


def main():
    install = sys.argv[1] if len(sys.argv) > 1 else DEFAULT_INSTALL
    build = os.path.join(ROOT, 'build')
    unpacked = os.path.join(build, 'unpacked', 'dosbox')   # where the other tools read them
    os.makedirs(unpacked, exist_ok=True)
    for name in ('ARMOUR', 'ARMOUR.EXE', 'FILM', 'PSYG', 'SOUND.EXE'):
        src = os.path.join(install, name)
        if os.path.exists(src):
            subprocess.check_call([sys.executable, os.path.join(HERE, 'unpack_exe.py'), src,
                                   os.path.join(unpacked, name)])

    for arc in ('ARMOUR', 'FILM'):
        d = open(os.path.join(unpacked, arc), 'rb').read()
        base, entries = shadow_archive.read_dir(d)
        out = os.path.join(build, 'data', arc.lower())
        os.makedirs(out, exist_ok=True)
        for e in entries:
            raw = d[base + e['offset']:base + e['offset'] + e['size']]
            # FILM's members are LZHUF (docs/formats/FILM.md), ARMOUR's LZSS
            data = lzhuf.decompress(raw) if arc == 'FILM' else decompress(raw)[0]
            open(os.path.join(out, e['name']), 'wb').write(data)
        print('%s: %d members -> %s' % (arc, len(entries), out))

    image = MZ(os.path.join(unpacked, 'ARMOUR')).image
    pal, pal16 = game_palette(image), ega_palette(image)
    png = os.path.join(build, 'png')
    os.makedirs(png, exist_ok=True)
    data = os.path.join(build, 'data', 'armour')
    n = 0
    for f in sorted(os.listdir(data)):
        stem, ext = os.path.splitext(f)
        d = open(os.path.join(data, f), 'rb').read()
        if ext == '.25Z':
            imgs, p = spgr.read_images(d, 8), pal
        elif ext == '.ENC' and (d[:4] == b'SPGR' or os.path.exists(os.path.join(data, stem + '.25Z'))):
            imgs, p = spgr.read_images(d, 4), pal16
        else:
            continue
        for i, (w, h, pix) in enumerate(imgs):
            spgr.save_png(os.path.join(png, '%s%s_%02d.png' % (stem, ext.replace('.', '_'), i)), w, h, pix, p)
            n += 1
    print('%d pictures -> %s' % (n, png))


if __name__ == '__main__':
    main()
