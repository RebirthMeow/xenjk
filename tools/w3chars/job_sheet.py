"""Review sheets of a townsfolk model's job clips, one sheet per job, rendered offline in Blender (no game).

blender -b -noaudio --python tools/w3chars/job_sheet.py -- <model pack.png.pk3> <gla> <clips.frames> <groups.json> <out dir>
    [--model w3b_trader] [--moments 4] [--size 240x320] [--only job,job]

<groups.json>: {"<sheet name>": {"title": "...", "lines": ["..."], "clips": [{"name": <clips.frames row>, "label": ["..."]}]}}
(the job table writer makes it). The model's own GLM (from the pack), skinned in numpy by the decoded <gla> exactly as
the engine does (pool decode, parent chain, 4 weights), drawn with the pack's PNG albedo (Workbench, flat studio light).
One row per clip in the job's order: its label, then a three-quarter front view at <moments> evenly spaced frames (the
first and the last included) and a side view (the model's left) at the middle one. Orthographic, one scale per sheet;
the floor is a checker of 1 m squares (37.5 u) at Z 0 (W3's floor under the clip), so float and sink read directly.
Writes <out dir>/<sheet name>.jpg.
"""
import bpy, sys, os, math, zipfile, tempfile, json
import numpy as np
from mathutils import Vector

argv = sys.argv[sys.argv.index('--') + 1:]
def opt(n, d=None):
    if n in argv:
        i = argv.index(n); v = argv[i + 1]; del argv[i:i + 2]; return v
    return d
MODEL = opt('--model'); MOMENTS = int(opt('--moments', 4)); W, H = (int(x) for x in opt('--size', '240x320').split('x'))
ONLY = opt('--only'); ONLY = set(ONLY.split(',')) if ONLY else None
PK3, GLA, FRAMES, GROUPS, OUTD = argv[:5]
os.makedirs(OUTD, exist_ok=True)
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'cloth', 'pipeline', 'model'))
sys.path.insert(0, os.path.join(HERE, '..', 'cloth', 'pipeline', 'skeleton'))
import jka, jkagla
from PIL import Image, ImageDraw

tmp = tempfile.mkdtemp(prefix='job_sheet_')
zf = zipfile.ZipFile(PK3)
glm_name = next(n for n in zf.namelist() if n.endswith('/model.glm') and (MODEL is None or '/%s/' % MODEL in n))
mdir = glm_name.rsplit('/', 1)[0]; MODEL = MODEL or mdir.rsplit('/', 1)[1]
for n in zf.namelist():
    if n.startswith(mdir + '/') or n.startswith('shaders/'): zf.extract(n, tmp)
m = jka.read_glm(os.path.join(tmp, glm_name))
g = jkagla.read(GLA); D = jkagla.decode_pool(g['pool'])
par = [b['parent'] for b in g['bones']]
shader_txt = zf.read('shaders/%s.shader' % MODEL).decode()
cut = set()
for blk in shader_txt.split('\n\n'):
    if 'alphaFunc' in blk: cut.add(blk.strip().split('\n')[0].strip())
skin = {}
for line in zf.read(mdir + '/model_default.skin').decode().splitlines():
    if ',' in line: s, sh = line.split(',', 1); skin[s.strip()] = sh.strip()
rows = {}
for line in open(FRAMES):
    if line.startswith('//') or not line.strip(): continue
    p = line.split(); rows[p[0]] = dict(name=p[0], first=int(p[1]), end=int(p[2]), loops=p[4] == '1')
groups = json.load(open(GROUPS))

co, wt, bn, uv, tris, mat_of_tri, mats = [], [], [], [], [], [], []
for si, (s, sd) in enumerate(zip(m['lods'][0], m['surfaces'])):
    shader = skin.get(sd['name'], sd['shader'])
    if sd['name'].startswith('*') or shader == '*off' or '/' not in shader: continue   # tags, surfaces the skin turns off
    if shader not in mats: mats.append(shader)
    base = len(co)
    for v in s['verts']:
        co.append(v['co']); uv.append((v['uv'][0], 1 - v['uv'][1]))
        wt.append(v['w'] + [0] * (4 - len(v['w']))); bn.append([s['brefs'][b] for b in v['b']] + [0] * (4 - len(v['b'])))
    for t in s['tris']:
        tris.append((base + t[2], base + t[1], base + t[0])); mat_of_tri.append(mats.index(shader))
co, wt, bn, uv = np.array(co), np.array(wt), np.array(bn), np.array(uv)

def skinned(fr):
    A = np.tile(np.eye(4), (len(par), 1, 1)); A[:, :3] = D[g['idx'][fr]]
    F = A.copy()
    for i, p in enumerate(par):
        if p >= 0: F[i] = F[p] @ A[i]
    P = np.zeros_like(co)
    for k in range(4):
        P += wt[:, k:k + 1] * (np.einsum('nij,nj->ni', F[bn[:, k], :3, :3], co) + F[bn[:, k], :3, 3])
    return P

for o in list(bpy.data.objects): bpy.data.objects.remove(o)
me = bpy.data.meshes.new(MODEL)
me.from_pydata([tuple(p) for p in co], [], tris)
me.polygons.foreach_set('material_index', mat_of_tri)
me.polygons.foreach_set('use_smooth', [True] * len(tris))
ul = me.uv_layers.new(name='uv')
li = np.array([l.vertex_index for l in me.loops]); ul.data.foreach_set('uv', uv[li].ravel())
for sh in mats:
    mt = bpy.data.materials.new(sh.rsplit('/', 1)[1]); mt.use_nodes = True
    nt = mt.node_tree; bsdf = next(n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED')
    png = os.path.join(tmp, sh + '.png')
    if os.path.exists(png):
        tx = nt.nodes.new('ShaderNodeTexImage'); tx.image = bpy.data.images.load(png)
        nt.links.new(tx.outputs['Color'], bsdf.inputs['Base Color']); nt.nodes.active = tx
        if sh in cut:
            nt.links.new(tx.outputs['Alpha'], bsdf.inputs['Alpha'])
    else:
        bsdf.inputs['Base Color'].default_value = (1, 0, 1, 1)   # missing texture shows magenta
        mt.diffuse_color = (1, 0, 1, 1)
    me.materials.append(mt)
ob = bpy.data.objects.new(MODEL, me); bpy.context.scene.collection.objects.link(ob)

sc = bpy.context.scene
sc.render.engine = 'BLENDER_WORKBENCH'
sc.display.shading.light = 'STUDIO'; sc.display.shading.color_type = 'TEXTURE'
sc.display.shading.show_shadows = True; sc.display.shading.show_cavity = False
sc.render.resolution_x, sc.render.resolution_y = W, H; sc.render.resolution_percentage = 100
sc.view_settings.view_transform = 'Standard'
sc.render.film_transparent = False
# floor: 1 m (37.5 u) checker at Z 0, from an image (Workbench draws image textures, not procedural ones)
ck = np.zeros((64, 64, 4), np.float32); ck[..., 3] = 1
for yy in range(64):
    for xx in range(64): ck[yy, xx, :3] = 0.46 if ((xx // 32) + (yy // 32)) % 2 else 0.33
fimg = bpy.data.images.new('checker', 64, 64); fimg.pixels.foreach_set(ck.ravel())
span = 600.0
fm = bpy.data.meshes.new('floor'); fm.from_pydata([(-span, -span, 0), (span, -span, 0), (span, span, 0), (-span, span, 0)], [], [(0, 1, 2, 3)])
fl = fm.uv_layers.new(name='uv'); rep = span * 2 / 75.0   # one image = 2 x 2 squares = 75 u
fl.data.foreach_set('uv', [0, 0, rep, 0, rep, rep, 0, rep])
fmat = bpy.data.materials.new('floor'); fmat.use_nodes = True; nt = fmat.node_tree
tx = nt.nodes.new('ShaderNodeTexImage'); tx.image = fimg; tx.interpolation = 'Closest'; nt.nodes.active = tx
nt.links.new(tx.outputs['Color'], next(n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED').inputs['Base Color'])
fm.materials.append(fmat)
fo = bpy.data.objects.new('floor', fm); sc.collection.objects.link(fo)
cam = bpy.data.cameras.new('cam'); co_ = bpy.data.objects.new('cam', cam); sc.collection.objects.link(co_); sc.camera = co_
cam.type = 'ORTHO'; cam.clip_end = 10000

def shoot(P, view, mid, size, path):
    me.vertices.foreach_set('co', P.ravel()); me.update()
    # the model faces -Y: three-quarter front left, or its left side (+X), both slightly from above
    d = Vector((1, 0, 0.12)).normalized() if view == 'side' else Vector((0.6, -0.8, 0.3)).normalized()
    cam.ortho_scale = size
    co_.location = mid + d * 2000
    co_.rotation_euler = (-d).to_track_quat('-Z', 'Y').to_euler()
    sc.render.filepath = path; bpy.ops.render.render(write_still=True)
    return Image.open(path).convert('RGB')

LW = 300; LH = 16
index = []
for gname, grp in groups.items():
    if ONLY and gname not in ONLY: continue
    clips = [c for c in grp['clips'] if c['name'] in rows]
    if not clips: continue
    # frames to draw and the sheet's one scale
    plan = []; lo = np.full(3, 1e9); hi = np.full(3, -1e9)
    for c in clips:
        r = rows[c['name']]; n = r['end'] - r['first']
        ks = sorted({r['first'] + int(round(i * (n - 1) / max(1, MOMENTS - 1))) for i in range(MOMENTS)})
        Ps = [skinned(k) for k in ks]
        for P in Ps: lo = np.minimum(lo, P.min(0)); hi = np.maximum(hi, P.max(0))
        plan.append((c, r, ks, Ps))
    lo[2] = min(lo[2], 0)
    mid = Vector(((lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2))
    size = float(max(hi[2] - lo[2], max(hi[0] - lo[0], hi[1] - lo[1]) * H / W)) * 1.1
    size = max(size, 80.0)
    cells_w = W * (MOMENTS + 1)
    head = [grp.get('title', gname)] + grp.get('lines', [])
    top = LH * len(head) + 8
    sheet = Image.new('RGB', (LW + cells_w, top + H * len(plan)), (24, 24, 24)); dr = ImageDraw.Draw(sheet)
    for i, t in enumerate(head): dr.text((6, 4 + LH * i), t, fill=(240, 240, 240) if i == 0 else (180, 180, 180))
    for ri, (c, r, ks, Ps) in enumerate(plan):
        y = top + ri * H
        lab = [c['name'], 'frames %d-%d (end %d), %.2f s' % (r['first'], r['end'] - 1, r['end'], (r['end'] - r['first']) / 20.0)] + c.get('label', [])
        for i, t in enumerate(lab):
            dr.text((6, y + 6 + LH * i), t[:46], fill=(255, 220, 120) if i == 0 else (200, 200, 200))
        for i, (k, P) in enumerate(zip(ks, Ps)):
            im = shoot(P, 'front', mid, size, os.path.join(tmp, 'c.png')); sheet.paste(im, (LW + i * W, y))
            dr.text((LW + i * W + 4, y + 4), str(k), fill=(255, 255, 255))
        km = ks[len(ks) // 2]
        im = shoot(skinned(km), 'side', mid, size, os.path.join(tmp, 'c.png')); sheet.paste(im, (LW + MOMENTS * W, y))
        dr.text((LW + MOMENTS * W + 4, y + 4), 'side %d' % km, fill=(255, 255, 255))
        dr.line([(LW, y), (LW + cells_w, y)], fill=(60, 60, 60))
    out = os.path.join(OUTD, gname + '.jpg'); sheet.save(out, quality=85)
    index.append(dict(sheet=out, clips=len(plan)))
    print('job_sheet: %s %d clips' % (out, len(plan)), flush=True)
json.dump(index, open(os.path.join(OUTD, '_sheets_%s.json' % (os.getpid())), 'w'), indent=1)
print('job_sheet: done %d sheets' % len(index), flush=True)
