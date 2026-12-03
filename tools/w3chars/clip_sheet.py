"""Review sheet of in-game clip shots (clip_run.py): one row per clip, its rounds left to right.

python -I tools/w3chars/clip_sheet.py <out.jpg> <run dir> [<run dir> ...] [--model w3b_trader] [--report clips_report.json ...]
    [--crop 400:880] [--height 300]

Each shot is cropped to the model in the middle of the view (x range of the 1280x720 capture). --report adds each
clip's frame count and vertex error (w3_clips.py) to its label.
"""
import sys, json
from pathlib import Path
from PIL import Image, ImageDraw

args = sys.argv[1:]
def opt(n, d=None, many=False):
    out = []
    while n in args:
        i = args.index(n); out.append(args[i + 1]); del args[i:i + 2]
    return out if many else (out[-1] if out else d)
MODEL = opt('--model'); REPORTS = opt('--report', many=True)
X0, X1 = (int(x) for x in opt('--crop', '400:880').split(':')); CH = int(opt('--height', 300))
OUT = args[0]; RUNS = [Path(a) for a in args[1:]]
err = {}
for r in REPORTS:
    for c in json.load(open(r))['clips']: err[c['name']] = c
rows = []
for rd in RUNS:
    j = json.load(open(rd / 'clip_run.json'))
    for i, c in enumerate(j['clips']):
        if MODEL and c['model'] != MODEL: continue
        ims = []
        for k in range(j['rounds']):
            p = rd / 'home' / 'base' / 'screenshots' / ('m%02d_r%d.jpg' % (i, k))
            im = Image.open(p).convert('RGB').crop((X0, 0, X1, 720)) if p.exists() else Image.new('RGB', (X1 - X0, 720), (30, 30, 30))
            ims.append(im.resize((round(im.size[0] * CH / im.size[1]), CH), Image.LANCZOS))
        e = err.get(c['name'])
        label = [c['model'], c['name'], '%.1f s, frames %d-%d' % (c['seconds'], c['first'], c['end'])]
        if e: label.append('loops' if e['loops'] else 'one-shot')
        if e: label.append('err p99 %.2f u, max %.1f' % (e['err_p99'], e['err_max']))
        rows.append((label, ims))
LW = 330
W = LW + max(sum(i.size[0] for i in ims) for _, ims in rows)
sheet = Image.new('RGB', (W, CH * len(rows)), (24, 24, 24)); d = ImageDraw.Draw(sheet)
for r, (label, ims) in enumerate(rows):
    y = r * CH; x = LW
    for n, t in enumerate(label):
        d.text((8, y + 10 + 18 * n), t[:50], fill=(255, 220, 80) if n == 1 else (200, 200, 200))
    for im in ims: sheet.paste(im, (x, y)); x += im.size[0]
sheet.save(OUT, quality=88)
print(OUT, sheet.size, len(rows), 'clips')
