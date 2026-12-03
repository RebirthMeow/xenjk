"""Contact sheet: per model, the W3 reference stills (w3_render_ref.py) above the in-game shots (look_run.py).

python -I tools/w3chars/contact_sheet.py <out.jpg> <label>=<ref prefix>=<screenshot prefix> [...] [--views front,front34,side,back,face]
    [--crop 390:890]

<ref prefix>_<view>.png and <screenshot prefix>_<view>.jpg; in-game shots are cropped to the given x range (1280x720
captures, the player in the middle). Each cell is scaled to one height.
"""
import sys
from PIL import Image, ImageDraw

args = sys.argv[1:]
def opt(n, d):
    if n in args:
        i = args.index(n); v = args[i + 1]; del args[i:i + 2]; return v
    return d
VIEWS = opt('--views', 'front,front34,side,back,face').split(',')
X0, X1 = (int(x) for x in opt('--crop', '390:890').split(':'))
OUT = args[0]; rows = [a.split('=') for a in args[1:]]
CH = 360; LW = 150
cells = []
for label, ref, shot in rows:
    for kind, pre, ext in (('W3 (Blender, add-on materials)', ref, '.png'), ('xenjk (in game)', shot, '.jpg')):
        ims = []
        for v in VIEWS:
            try:
                im = Image.open(pre + '_' + v + ext).convert('RGB')
            except OSError:
                im = Image.new('RGB', (250, CH), (30, 30, 30))
            if ext == '.jpg': im = im.crop((X0, 0, X1, im.size[1]))
            ims.append(im.resize((round(im.size[0] * CH / im.size[1]), CH), Image.LANCZOS))
        cells.append((label, kind, ims))
wmax = max(sum(i.size[0] for i in ims) for _, _, ims in cells) + LW
sheet = Image.new('RGB', (wmax, CH * len(cells)), (24, 24, 24)); d = ImageDraw.Draw(sheet)
for r, (label, kind, ims) in enumerate(cells):
    y = r * CH; x = LW
    d.text((6, y + 8), label, fill=(255, 220, 80)); d.text((6, y + 26), kind, fill=(200, 200, 200))
    for im in ims: sheet.paste(im, (x, y)); x += im.size[0]
sheet.save(OUT, quality=90)
print(OUT, sheet.size)
