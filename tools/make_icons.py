"""Builds the application icons for every platform from assets/icon/icon_source.jpg.

The source is the round Armour-Geddon badge on a black square; the corners are
made transparent with an anti-aliased circular mask. Outputs (assets/icon/):
  icon_1024.png         master (macOS/iOS App Store, Android Play Store 512 from it)
  armour-geddon.ico     Windows (16..256)
  armour-geddon.icns    macOS
  ios/AppIcon-*.png     iOS sizes (opaque: iOS forbids alpha, black background)
  android/mipmap-*/ic_launcher.png
"""
import os

from PIL import Image, ImageDraw

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIR = os.path.join(ROOT, 'assets', 'icon')


def masked(src):
    n = 1024
    im = src.convert('RGB').resize((n, n), Image.LANCZOS)
    ss = 4
    mask = Image.new('L', (n * ss, n * ss), 0)
    ImageDraw.Draw(mask).ellipse((0, 0, n * ss - 1, n * ss - 1), fill=255)
    out = im.convert('RGBA')
    out.putalpha(mask.resize((n, n), Image.LANCZOS))
    return out


def main():
    master = masked(Image.open(os.path.join(DIR, 'icon_source.jpg')))
    master.save(os.path.join(DIR, 'icon_1024.png'))
    master.save(os.path.join(DIR, 'armour-geddon.ico'),
                sizes=[(s, s) for s in (16, 24, 32, 48, 64, 128, 256)])
    master.save(os.path.join(DIR, 'armour-geddon.icns'))
    opaque = Image.new('RGB', master.size, (0, 0, 0))
    opaque.paste(master, mask=master.split()[3])
    os.makedirs(os.path.join(DIR, 'ios'), exist_ok=True)
    for s in (20, 29, 40, 58, 60, 76, 80, 87, 120, 152, 167, 180, 1024):
        opaque.resize((s, s), Image.LANCZOS).save(os.path.join(DIR, 'ios', 'AppIcon-%d.png' % s))
    for name, s in (('mdpi', 48), ('hdpi', 72), ('xhdpi', 96), ('xxhdpi', 144), ('xxxhdpi', 192)):
        d = os.path.join(DIR, 'android', 'mipmap-' + name)
        os.makedirs(d, exist_ok=True)
        master.resize((s, s), Image.LANCZOS).save(os.path.join(d, 'ic_launcher.png'))
    master.resize((512, 512), Image.LANCZOS).save(os.path.join(DIR, 'android', 'play_store_512.png'))
    print('icons written to', DIR)


if __name__ == '__main__':
    main()
