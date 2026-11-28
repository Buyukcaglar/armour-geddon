"""Contact sheet of one screen of tools/test/switch_matrix.sh: a row per start state (VGA
or EGA, enhanced or original), columns = started natively, then S, G, SG, SS, each labelled
with the state it ends in. usage: switch_sheet.py <outroot> <screen> -> <outroot>/<screen>.png"""
import sys, os
from PIL import Image, ImageDraw

root, name = sys.argv[1], sys.argv[2]
W, H = 480, 300
NAMES = {'01': 'VGA enh', '00': 'VGA orig', '11': 'EGA enh', '10': 'EGA orig'}
def target(st, act):
    d, e = int(st[0]), int(st[1])
    if 'S' in act and act != 'SS': d ^= 1
    if 'G' in act: e ^= 1
    return f'{d}{e}'
def img(st, act):
    p = os.path.join(root, name, f'{st}_{act}', 'final_hd.bmp')
    if not os.path.exists(p):
        return Image.new('RGB', (W, H), (255, 0, 255))
    return Image.open(p).convert('RGB').resize((W, H), Image.BILINEAR)
acts = ['nat', 'S', 'G', 'SG', 'SS']
sheet = Image.new('RGB', (W * 5, (H + 20) * 4), (40, 40, 40))
dr = ImageDraw.Draw(sheet)
for r, st in enumerate(['01', '00', '11', '10']):
    for c, act in enumerate(acts):
        x, y = c * W, r * (H + 20)
        sheet.paste(img(st, act), (x, y + 20))
        t = NAMES[st] + (' native' if act == 'nat' else f' +{act} -> {NAMES[target(st, act)]}')
        dr.text((x + 4, y + 4), t, fill=(255, 255, 0))
sheet.save(os.path.join(root, f'{name}.png'))
