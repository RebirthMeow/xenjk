"""Solo pose sheets: one or more models side by side, each posed by its own GLA at given frames, rendered offline in
Blender (Workbench, flat studio light, a colour per surface so twists and creases read; no game, no scene).

blender -b -noaudio --python tools/w3chars/pose_sheet.py -- <spec.json> <out.jpg> [--size 260x360] [--head]

spec: {"title": "...", "models": [{"name", "pk3", "model" (models/players/<model>), "gla"}],
       "rows": [{"label": "...", "frames": [[frame per model], ...moments]}]}
Each row: for each moment, every model at its frame (three-quarter front), so a cameo and the townsfolk it was
retargeted from stand next to each other. --head adds a close-up of the head and hands at the middle moment.
"""
import bpy, sys, os, zipfile, tempfile, json, colorsys
import numpy as np
from mathutils import Vector

argv = sys.argv[sys.argv.index('--') + 1:]
def opt(n, d=None):
    if n in argv:
        i = argv.index(n); v = argv[i + 1]; del argv[i:i + 2]; return v
    return d
W, H = (int(x) for x in opt('--size', '260x360').split('x'))
HEAD = '--head' in argv
if HEAD: argv.remove('--head')
FOCUS = opt('--focus')       # bone name: the close-up frames that bone (30 u) instead of the head
SIDE = '--side' in argv     # the model's left side instead of three-quarter front (head pitch reads directly)
if SIDE: argv.remove('--side')
SPEC, OUT = argv[:2]
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'cloth', 'pipeline', 'model'))
sys.path.insert(0, os.path.join(HERE, '..', 'cloth', 'pipeline', 'skeleton'))
import jka, jkagla
from PIL import Image, ImageDraw

spec = json.load(open(SPEC))
tmp = tempfile.mkdtemp(prefix='pose_sheet_')
sc = bpy.context.scene
for o in list(bpy.data.objects): bpy.data.objects.remove(o)
sc.render.engine = 'BLENDER_WORKBENCH'
sc.display.shading.light = 'STUDIO'; sc.display.shading.color_type = 'MATERIAL'
sc.display.shading.show_shadows = False; sc.display.shading.show_cavity = True
sc.render.resolution_x, sc.render.resolution_y = W, H; sc.render.resolution_percentage = 100
sc.view_settings.view_transform = 'Standard'
cam = bpy.data.cameras.new('cam'); camo = bpy.data.objects.new('cam', cam); sc.collection.objects.link(camo); sc.camera = camo
cam.type = 'ORTHO'; cam.clip_end = 10000

models = []
for k, M in enumerate(spec['models']):
    z = zipfile.ZipFile(M['pk3'])
    gn = next(n for n in z.namelist() if n.lower() == 'models/players/%s/model.glm' % M['model'].lower())
    p = os.path.join(tmp, '%d.glm' % k); open(p, 'wb').write(z.read(gn))
    m = jka.read_glm(p)
    skin = {}
    sn = next((n for n in z.namelist() if n.lower() == 'models/players/%s/model_default.skin' % M['model'].lower()), None)
    if sn:
        for line in z.read(sn).decode('latin-1').splitlines():
            if ',' in line:
                s, sh = line.split(',', 1); skin[s.strip().lower()] = sh.strip()
    g = jkagla.read(M['gla']); D = jkagla.decode_pool(g['pool'])
    par = [b['parent'] for b in g['bones']]
    co, wt, bn, tris, mt, names = [], [], [], [], [], []
    for si, (s, sd) in enumerate(zip(m['lods'][0], m['surfaces'])):
        sh = skin.get(sd['name'].lower(), sd['shader'])
        if sd['name'].startswith('*') or sd['flags'] or sh == '*off' or '_cap_' in sd['name'].lower():
            continue
        base = len(co)
        for v in s['verts']:
            co.append(v['co']); wt.append(v['w'] + [0] * (4 - len(v['w'])))
            bn.append([s['brefs'][b] for b in v['b']] + [0] * (4 - len(v['b'])))
        for t in s['tris']:
            tris.append((base + t[2], base + t[1], base + t[0])); mt.append(len(names))
        names.append(sd['name'])
    me = bpy.data.meshes.new(M['name']); me.from_pydata([tuple(c) for c in co], [], tris)
    me.polygons.foreach_set('material_index', mt); me.polygons.foreach_set('use_smooth', [True] * len(tris))
    for i, n in enumerate(names):
        h = (i * 0.618) % 1.0
        r, gg, b = colorsys.hsv_to_rgb(h, 0.35, 0.85)
        if any(x in n.lower() for x in ('head', 'face', 'eye', 'hair')):
            r, gg, b = colorsys.hsv_to_rgb(h, 0.2, 0.95)
        mat = bpy.data.materials.new('%s_%s' % (M['name'], n)); mat.diffuse_color = (r, gg, b, 1); me.materials.append(mat)
    ob = bpy.data.objects.new(M['name'], me); sc.collection.objects.link(ob)
    rest = np.array([np.array(b['base'])[:, 3] for b in g['bones']])
    bnames = [b['name'] for b in g['bones']]
    models.append(dict(rest=rest, bnames=bnames, me=me, ob=ob, co=np.array(co), wt=np.array(wt), bn=np.array(bn), D=D, idx=g['idx'], par=par,
                       name=M['name']))
    print('pose_sheet: %s %d verts %d surfaces' % (M['name'], len(co), len(names)), flush=True)

def skinned(md, fr):
    A = np.tile(np.eye(4), (len(md['par']), 1, 1)); A[:, :3] = md['D'][md['idx'][fr]]
    F = A.copy()
    for i, p in enumerate(md['par']):
        if p >= 0: F[i] = F[p] @ A[i]
    if FOCUS:
        b = md['bnames'].index(FOCUS)
        md['focus'] = F[b, :3, :3] @ md['rest'][b] + F[b, :3, 3]
    P = np.zeros_like(md['co'])
    for k in range(4):
        P += md['wt'][:, k:k + 1] * (np.einsum('nij,nj->ni', F[md['bn'][:, k], :3, :3], md['co']) + F[md['bn'][:, k], :3, 3])
    return P

def shoot(md, P, path, close=False):
    for o in models: o['ob'].hide_render = o is not md
    md['me'].vertices.foreach_set('co', P.ravel()); md['me'].update()
    lo, hi = P.min(0), P.max(0)
    if close and FOCUS:
        c = md['focus']; lo, hi = c - 15, c + 15
    elif close:   # head and shoulders
        top = hi[2]; lo = np.array([lo[0], lo[1], top - 0.33 * (top - lo[2])])
        sel = P[:, 2] > lo[2]; lo, hi = P[sel].min(0), P[sel].max(0)
    mid = Vector(((lo + hi) / 2).tolist())
    d = Vector((1, 0, 0.02)).normalized() if SIDE else Vector((0.55, -0.83, 0.12)).normalized()   # the model faces -Y
    cam.ortho_scale = float(max(hi[2] - lo[2], max(hi[0] - lo[0], hi[1] - lo[1]) * H / W)) * 1.08
    camo.location = mid + d * 3000; camo.rotation_euler = (-d).to_track_quat('-Z', 'Y').to_euler()
    sc.render.filepath = path; bpy.ops.render.render(write_still=True)
    return Image.open(path).convert('RGB')

LW, LH = 230, 15
rows = spec['rows']
nm = len(models)
cols = max(len(r['frames']) for r in rows) * nm + (nm if HEAD else 0)
sheet = Image.new('RGB', (LW + cols * W, 24 + H * len(rows)), (24, 24, 24)); dr = ImageDraw.Draw(sheet)
dr.text((6, 5), spec.get('title', ''), fill=(240, 240, 240))
for ri, r in enumerate(rows):
    y = 24 + ri * H
    for i, t in enumerate(r['label'] if isinstance(r['label'], list) else [r['label']]):
        dr.text((6, y + 6 + LH * i), t[:38], fill=(255, 220, 120) if i == 0 else (200, 200, 200))
    x = LW
    for fs in r['frames']:
        for md, f in zip(models, fs):
            if f is not None:
                sheet.paste(shoot(md, skinned(md, f), os.path.join(tmp, 'c.png')), (x, y))
                dr.text((x + 4, y + 4), '%s %d' % (md['name'], f), fill=(255, 255, 255))
            x += W
    if HEAD:
        fs = r['frames'][len(r['frames']) // 2]
        for md, f in zip(models, fs):
            if f is not None:
                sheet.paste(shoot(md, skinned(md, f), os.path.join(tmp, 'c.png'), close=True), (x, y))
                dr.text((x + 4, y + 4), 'head %d' % f, fill=(255, 255, 255))
            x += W
    dr.line([(LW, y), (LW + cols * W, y)], fill=(60, 60, 60))
    print('pose_sheet: row %d/%d' % (ri + 1, len(rows)), flush=True)
sheet.save(OUT, quality=88)
print('pose_sheet: wrote', OUT, flush=True)
