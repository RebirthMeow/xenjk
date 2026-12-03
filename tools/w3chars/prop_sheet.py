"""Contact sheet of a held-props pack (make_props.py), read back from the written MD3s and PNG textures (runs in Blender).

blender -b -noaudio --python tools/w3chars/prop_sheet.py -- <props.png.pk3> <out prefix> [--view front|side|top ...]
    [--cols 8] [--res 2400]

Decodes every <root>/<tag>/model.md3 in the pack (its own reader: positions /64, lat-long normals, v flipped back,
triangles reversed back) with the surfaces' PNG textures, lays the props out on a grid at their true size and renders
each --view with Workbench (texture colour), orthographic: front looks along +Y (X right, Z up), side along -X (Y right),
top down -Z. Each cell has the prop's name, a 37.5 u (1 m) bar under it and its origin axes (X red, Y green, Z blue,
4 u): the origin is the W3 slot bone the prop hangs from. Writes <out prefix>_<view>.png.
"""
import bpy, sys, os, io, math, struct, zipfile, tempfile
import numpy as np

argv = sys.argv[sys.argv.index('--') + 1:]
PK3, OUTP = argv[0], argv[1]
VIEWS = [argv[i + 1] for i, a in enumerate(argv) if a == '--view'] or ['front']
COLS = int(argv[argv.index('--cols') + 1]) if '--cols' in argv else 8
RES = int(argv[argv.index('--res') + 1]) if '--res' in argv else 2400

def read_md3(b):
    ident, ver, name, flags, nfr, ntag, nsurf, nskin, ofr, otag, osurf, oend = struct.unpack_from('<4si64siiiiiiiii', b, 0)
    assert ident == b'IDP3' and ver == 15
    out = []; p = osurf
    for _ in range(nsurf):
        (sid, sname, sflags, snf, nsh, nv, nt, otri, osh, ost, oxyz, send) = struct.unpack_from('<4s64siiiiiiiiii', b, p)
        shader = b[p + osh:p + osh + 64].split(b'\0')[0].decode()
        tri = np.frombuffer(b, '<i4', nt * 3, p + otri).reshape(-1, 3)
        st = np.frombuffer(b, '<f4', nv * 2, p + ost).reshape(-1, 2)
        xyz = np.frombuffer(b, '<i2', nv * 4, p + oxyz).reshape(-1, 4)
        out.append(dict(name=sname.split(b'\0')[0].decode(), shader=shader, tri=tri[:, ::-1].copy(),
                        uv=np.c_[st[:, 0], 1 - st[:, 1]], pos=xyz[:, :3] / 64.0))
        p += send
    return out

z = zipfile.ZipFile(PK3)
tmp = tempfile.mkdtemp(prefix='propsheet_')
for o in list(bpy.data.objects): bpy.data.objects.remove(o)
models = sorted(n for n in z.namelist() if n.endswith('/model.md3'))
imgs = {}
def material(shader):
    if shader in bpy.data.materials: return bpy.data.materials[shader]
    m = bpy.data.materials.new(shader); m.use_nodes = True
    nt = m.node_tree; bsdf = nt.nodes.get('Principled BSDF')
    for ext in ('.png', '.tga', '.jpg'):
        if shader + ext in z.namelist():
            fn = os.path.join(tmp, shader.replace('/', '_') + ext)
            open(fn, 'wb').write(z.read(shader + ext))
            im = bpy.data.images.load(fn); tx = nt.nodes.new('ShaderNodeTexImage'); tx.image = im
            nt.links.new(tx.outputs['Color'], bsdf.inputs['Base Color'])
            break
    return m

def stick(name, a, b, col, r=0.25):
    bpy.ops.mesh.primitive_cylinder_add(radius=r, depth=float(np.linalg.norm(np.subtract(b, a))), vertices=8)
    o = bpy.context.object; o.name = name
    d = np.subtract(b, a); o.location = tuple((np.add(a, b)) / 2)
    o.rotation_mode = 'QUATERNION'
    from mathutils import Vector
    o.rotation_quaternion = Vector((0, 0, 1)).rotation_difference(Vector(tuple(d)))
    m = bpy.data.materials.new(name); m.diffuse_color = col; o.data.materials.append(m); o.color = col
    return o

def label(txt, loc, rot, size=2.2):
    bpy.ops.object.text_add(location=loc, rotation=rot); t = bpy.context.object; t.data.body = txt; t.data.size = size
    if 'label' not in bpy.data.materials: bpy.data.materials.new('label').diffuse_color = (1, 1, 1, 1)
    t.data.materials.append(bpy.data.materials['label'])
    return t

objs = []
for n in models:
    tag = n.split('/')[-2]
    col = bpy.data.collections.new(tag); bpy.context.scene.collection.children.link(col)
    parts = []
    for s in read_md3(z.read(n)):
        me = bpy.data.meshes.new(s['name']); me.from_pydata(s['pos'].tolist(), [], s['tri'].tolist())
        uvl = me.uv_layers.new(); loops = s['tri'].ravel()
        uvl.data.foreach_set('uv', s['uv'][loops].ravel())
        me.materials.append(material(s['shader']))
        o = bpy.data.objects.new(s['name'], me); col.objects.link(o); parts.append(o)
    allp = np.concatenate([np.array([v.co for v in o.data.vertices]) for o in parts])
    objs.append((tag, parts, allp.min(0), allp.max(0)))

def layout(view):
    # axis in the picture: (right, up) as model axes; depth axis ignored
    R, U = {'front': (0, 2), 'side': (1, 2), 'top': (0, 1)}[view]
    for c in list(bpy.data.objects):
        if c.name.startswith(('__ax', '__bar', '__lbl')): bpy.data.objects.remove(c)
    x = 0; y = 0; rowh = 0; k = 0; cellw = 0
    rows = [objs[i:i + COLS] for i in range(0, len(objs), COLS)]
    placed = []
    yoff = 0
    for row in rows:
        h = max(hi[U] - lo[U] for _, _, lo, hi in row) + 14
        xoff = 0
        for tag, parts, lo, hi in row:
            w = max(hi[R] - lo[R], 38) + 8
            # cell origin: place the prop so its bbox's left/bottom sits at the cell's left/bottom + margin
            shift = np.zeros(3)
            shift[R] = xoff + 4 - lo[R]; shift[U] = -yoff - h + 10 - lo[U]
            for o in parts: o.location = tuple(shift)
            org = shift.copy()
            for ai, colr in enumerate(((1, 0.1, 0.1, 1), (0.1, 1, 0.1, 1), (0.2, 0.4, 1, 1))):
                e = np.zeros(3); e[ai] = 4
                stick('__ax%s_%d' % (tag, ai), org, org + e, colr, 0.3)
            b0 = np.zeros(3); b0[R] = xoff + 4; b0[U] = -yoff - h + 6
            b1 = b0.copy(); b1[R] += 37.5
            stick('__bar' + tag, b0, b1, (0.95, 0.85, 0.2, 1), 0.35)
            lp = np.zeros(3); lp[R] = xoff + 4; lp[U] = -yoff - h + 1.5
            depth = [a for a in range(3) if a not in (R, U)][0]
            lp[depth] = -30 if view == 'front' else (30 if view == 'side' else 30)
            rot = {'front': (math.pi / 2, 0, 0), 'side': (math.pi / 2, 0, math.pi / 2), 'top': (0, 0, 0)}[view]
            label(tag, tuple(lp), rot, 2.0).name = '__lbl' + tag
            xoff += w
        cellw = max(cellw, xoff); yoff += h
    return R, U, cellw, yoff

sc = bpy.context.scene
sc.render.engine = 'BLENDER_WORKBENCH'
sh = sc.display.shading; sh.light = 'STUDIO'; sh.color_type = 'TEXTURE'; sh.background_type = 'VIEWPORT'
sh.background_color = (0.08, 0.08, 0.09)
sc.render.film_transparent = False
sc.view_settings.view_transform = 'Standard'
cam_d = bpy.data.cameras.new('cam'); cam_d.type = 'ORTHO'; cam = bpy.data.objects.new('cam', cam_d)
sc.collection.objects.link(cam); sc.camera = cam
for view in VIEWS:
    R, U, W_, H_ = layout(view)
    c = np.zeros(3); c[R] = W_ / 2; c[U] = -H_ / 2
    d = [a for a in range(3) if a not in (R, U)][0]
    if view == 'front': c[1] = -500; cam.rotation_euler = (math.pi / 2, 0, 0)
    elif view == 'side': c[0] = 500; cam.rotation_euler = (math.pi / 2, 0, math.pi / 2)
    else: c[2] = 500; cam.rotation_euler = (0, 0, 0)
    cam.location = tuple(c)
    cam_d.ortho_scale = max(W_, H_) * 1.02; cam_d.clip_end = 2000
    aspect = W_ / H_
    sc.render.resolution_x = RES if aspect >= 1 else int(RES * aspect)
    sc.render.resolution_y = int(RES / aspect) if aspect >= 1 else RES
    sc.render.filepath = '%s_%s.png' % (OUTP, view)
    bpy.ops.render.render(write_still=True)
    print('prop_sheet: wrote', sc.render.filepath, flush=True)
