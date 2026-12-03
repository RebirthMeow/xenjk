"""Clip sheet of a build_rig.py convert, rendered offline in Blender from the pack's own GLM, GLA and textures.

blender -b -noaudio --python tools/w3chars/rig_sheet.py -- <pack.png.pk3> <clips.frames> <out.jpg> [--model w3a_dog]
    [--moments 5] [--size 360x240] [--samples 12] [--label "W3 dog"]

No game: the GLM's vertices are skinned by the decoded GLA (the engine's pool decode, parent chain, 4 weights) in
numpy, drawn with the pack's PNG albedo (alpha test where the .shader has alphaFunc) under a neutral sun and grey sky
(Cycles, CPU). One row per clip of clips.frames: a three-quarter view of its first frame, then side views (the
animal's left, orthographic, one scale for the whole sheet) at evenly spaced moments. The floor is a checker of
1 m squares (37.5 units) at Z 0, so size and ground contact read directly; each row is labelled with the clip, its
frame range and loop flag, and the tallest vertex in that clip (units).
"""
import bpy, sys, os, io, math, zipfile, tempfile
import numpy as np
from mathutils import Vector

argv = sys.argv[sys.argv.index('--') + 1:]
def opt(n, d=None):
    if n in argv:
        i = argv.index(n); v = argv[i + 1]; del argv[i:i + 2]; return v
    return d
MODEL = opt('--model'); MOMENTS = int(opt('--moments', 5)); W, H = (int(x) for x in opt('--size', '360x240').split('x'))
SAMPLES = int(opt('--samples', 12)); LABEL = opt('--label', '')
PK3, FRAMES, OUT = argv[:3]
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'cloth', 'pipeline', 'model'))
sys.path.insert(0, os.path.join(HERE, '..', 'cloth', 'pipeline', 'skeleton'))
import jka, jkagla

tmp = tempfile.mkdtemp(prefix='rig_sheet_')
zf = zipfile.ZipFile(PK3)
glm_name = next(n for n in zf.namelist() if n.endswith('/model.glm') and (MODEL is None or '/%s/' % MODEL in n))
mdir = glm_name.rsplit('/', 1)[0]; MODEL = MODEL or mdir.rsplit('/', 1)[1]
zf.extractall(tmp)
m = jka.read_glm(os.path.join(tmp, glm_name))
g = jkagla.read(os.path.join(tmp, m['anim'] + '.gla')); D = jkagla.decode_pool(g['pool'])
par = [b['parent'] for b in g['bones']]
shader_txt = zf.read('shaders/%s.shader' % MODEL).decode()
cut = set()
for blk in shader_txt.split('\n\n'):
    if 'alphaFunc' in blk: cut.add(blk.strip().split('\n')[0].strip())
skin = {}
for line in zf.read(mdir + '/model_default.skin').decode().splitlines():
    if ',' in line: s, sh = line.split(',', 1); skin[s.strip()] = sh.strip()

clips = []
for line in open(FRAMES):
    if line.startswith('//') or not line.strip(): continue
    p = line.split(); clips.append(dict(name=p[0], first=int(p[1]), end=int(p[2]), loops=p[4] == '1'))

# ------------------------------------------------------------------ mesh
co, wt, bn, uv, tris, mat_of_tri, mats = [], [], [], [], [], [], []
for si, (s, sd) in enumerate(zip(m['lods'][0], m['surfaces'])):
    shader = skin.get(sd['name'], sd['shader'])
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
    bsdf.inputs['Roughness'].default_value = 0.7
    png = os.path.join(tmp, sh + '.png')
    if os.path.exists(png):
        tx = nt.nodes.new('ShaderNodeTexImage'); tx.image = bpy.data.images.load(png)
        nt.links.new(tx.outputs['Color'], bsdf.inputs['Base Color'])
        if sh in cut:
            gt = nt.nodes.new('ShaderNodeMath'); gt.operation = 'GREATER_THAN'; gt.inputs[1].default_value = 0.5
            nt.links.new(tx.outputs['Alpha'], gt.inputs[0]); nt.links.new(gt.outputs[0], bsdf.inputs['Alpha'])
    else:
        bsdf.inputs['Base Color'].default_value = (1, 0, 1, 1)   # missing texture shows magenta
    me.materials.append(mt)
ob = bpy.data.objects.new(MODEL, me); bpy.context.scene.collection.objects.link(ob)

# extent over every clip (one scale for the sheet)
samples = {}
lo = np.full(3, 1e9); hi = np.full(3, -1e9)
for c in clips:
    n = c['end'] - c['first']
    ks = sorted({c['first'] + int(round(i * (n - 1) / max(1, MOMENTS - 1))) for i in range(MOMENTS)})
    samples[c['name']] = ks
    zmax = -1e9
    for fr in range(c['first'], c['end'], max(1, n // 20)):
        P = skinned(fr); lo = np.minimum(lo, P.min(0)); hi = np.maximum(hi, P.max(0)); zmax = max(zmax, P[:, 2].max())
    c['height'] = zmax

sc = bpy.context.scene
sc.render.engine = 'CYCLES'; sc.cycles.device = 'CPU'; sc.cycles.samples = SAMPLES
sc.render.resolution_x, sc.render.resolution_y = W, H; sc.view_settings.view_transform = 'Standard'
world = bpy.data.worlds.new('w'); sc.world = world; world.use_nodes = True
bg = world.node_tree.nodes.get('Background'); bg.inputs[0].default_value = (0.55, 0.57, 0.6, 1); bg.inputs[1].default_value = 0.8
sun = bpy.data.lights.new('sun', 'SUN'); sun.energy = 3.0; so = bpy.data.objects.new('sun', sun)
so.rotation_euler = (math.radians(50), 0, math.radians(-30)); sc.collection.objects.link(so)
# floor: 1 m (37.5 u) checker at Z 0
span = float(max(hi[0] - lo[0], hi[1] - lo[1])) * 3 + 200
fm = bpy.data.meshes.new('floor'); fm.from_pydata([(-span, -span, 0), (span, -span, 0), (span, span, 0), (-span, span, 0)], [], [(0, 1, 2, 3)])
fo = bpy.data.objects.new('floor', fm); sc.collection.objects.link(fo)
fmat = bpy.data.materials.new('floor'); fmat.use_nodes = True; nt = fmat.node_tree
ck = nt.nodes.new('ShaderNodeTexChecker'); ck.inputs['Scale'].default_value = 1.0
ck.inputs['Color1'].default_value = (0.42, 0.42, 0.40, 1); ck.inputs['Color2'].default_value = (0.30, 0.30, 0.29, 1)
tc = nt.nodes.new('ShaderNodeTexCoord'); mp = nt.nodes.new('ShaderNodeMapping')
mp.inputs['Scale'].default_value = (1 / 75.0, 1 / 75.0, 1 / 75.0)   # checker Scale 1 = 2 squares per unit: 75 u -> 2 x 37.5 u
nt.links.new(tc.outputs['Object'], mp.inputs['Vector']); nt.links.new(mp.outputs['Vector'], ck.inputs['Vector'])
nt.links.new(ck.outputs['Color'], next(n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED').inputs['Base Color'])
fm.materials.append(fmat)
cam = bpy.data.cameras.new('cam'); co_ = bpy.data.objects.new('cam', cam); sc.collection.objects.link(co_); sc.camera = co_
cam.type = 'ORTHO'
size = float(max(hi[1] - lo[1], (hi[2] - min(lo[2], 0)) * W / H)) * 1.15
cam.ortho_scale = size; cam.clip_end = 10000
mid = Vector(((lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (min(lo[2], 0) + hi[2]) / 2))

def shoot(fr, view, path):
    P = skinned(fr); me.vertices.foreach_set('co', P.ravel()); me.update()
    if view == 'side':     # the animal's left (+X when it faces -Y), slightly from above
        d = Vector((1, 0, 0.12)).normalized()
    else:                  # three-quarter front left
        d = Vector((0.75, -0.65, 0.35)).normalized()
    co_.location = mid + d * 2000
    co_.rotation_euler = (-d).to_track_quat('-Z', 'Y').to_euler()
    sc.render.filepath = path; bpy.ops.render.render(write_still=True)

from PIL import Image, ImageDraw   # Blender's Python ships Pillow? fall back below
rows = []
for c in clips:
    cells = []
    p = os.path.join(tmp, '%s_34.png' % c['name']); shoot(c['first'], 'front34', p); cells.append(p)
    for k in samples[c['name']]:
        p = os.path.join(tmp, '%s_%d.png' % (c['name'], k)); shoot(k, 'side', p); cells.append(p)
    rows.append((c, cells))
    print('rig_sheet: %s %d shots' % (c['name'], len(cells)), flush=True)
LH = 22
sheet = Image.new('RGB', (W * (MOMENTS + 1), (H + LH) * len(rows) + LH), (24, 24, 24))
dr = ImageDraw.Draw(sheet)
dr.text((6, 4), '%s  %s   floor squares 1 m = 37.5 u; column 1 three-quarter at the first frame, then the left side at %d moments' % (
    MODEL, LABEL, MOMENTS), fill=(230, 230, 230))
for r, (c, cells) in enumerate(rows):
    y = LH + r * (H + LH)
    dr.text((6, y + 4), '%s  frames %d-%d (end %d)  loop %d  height %.1f u' % (c['name'], c['first'], c['end'] - 1, c['end'],
            c['loops'], c['height']), fill=(255, 220, 120))
    for i, p in enumerate(cells):
        sheet.paste(Image.open(p).convert('RGB'), (i * W, y + LH))
sheet.save(OUT, quality=90)
print('rig_sheet: wrote', OUT, flush=True)
