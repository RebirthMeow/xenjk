"""Witcher 3 character -> mesh/skeleton/texture export for the xenjk GLM builder (runs inside Blender 5.x).

blender -b -noaudio --python tools/w3chars/w3_export.py -- <entity.w2ent depot path> <appearance> <out dir> [--max-tex 4096]
    [--no-bake] [--save-blend] [--anims <set.w2anims>[:clip,clip...]] [--anim-fps 30] [--keep-placeholders] [--emit-dark]

Needs the community "witcher3_tools" Blender extension with its game path set (it reads the bundles of your own
install and uncooks what it needs into its uncook folder).

What it does (one run, one look):
  1. imports the entity with the named appearance (the add-on resolves the part templates, dye values and materials);
  2. keeps the drawn parts: drops shadow meshes (shadowmesh.w2mg), engine placeholder materials (diffuse <= 16 px, e.g.
     every *_neck_transition), duplicate copies of one mesh file, and material slots no face uses;
  3. merges the armatures by bone name: every bone's posed world matrix (main skeleton first, then the face rig, the
     dangles, then each part's own bones), each mesh evaluated at that bind pose in W3 world metres (Z up, faces +Y);
  4. bakes every kept material to one texture set on its first UV with Cycles: base colour (this carries the dye /
     colour shift, tint masks and variance colours exactly as the add-on's node groups draw them), roughness and a
     tangent-space normal (OpenGL green, the detail normals included); alpha is the source diffuse alpha.

Writes <out>/mesh.npz (per-corner arrays), <out>/mesh.json (parts, materials, bones), <out>/tex/<mat>_{d,r,n}.png.
Held props: an item .w2ent with an empty appearance (no armature: the meshes stay in the item's own frame), or a lone
.w2mesh path for an item whose cooked components the add-on does not read (an animated item: bind pose).
--anims samples the named clips of a W3 animation set on the main armature (the add-on decodes them) at --anim-fps:
<out>/anims.npz holds, per clip, every main-skeleton bone's world matrix per frame (W3 world metres) and anims.json the
clip names, frame counts and durations. Used for non-humanoid rigs (birds) whose GLA carries the game's own motion,
and (with --no-bake, into a separate dir) for people's job clips (w3_clips.py appends them to the model's own GLA).
"""
import bpy, sys, os, json, math, time, re
import numpy as np

argv = sys.argv[sys.argv.index('--') + 1:]
ENT, APP, OUT = argv[0].replace('/', chr(92)), argv[1], os.path.abspath(argv[2])   # depot paths use backslashes
def opt(name, default=None):
    return argv[argv.index(name) + 1] if name in argv else default
MAXTEX = int(opt('--max-tex', 4096))
BAKE = '--no-bake' not in argv
EMIT_DARK = '--emit-dark' in argv   # props: re-bake through an emission a colour far darker than its diffuse
KEEP_PH = '--keep-placeholders' in argv   # a prop whose material sets no textures (the graph's defaults)
os.makedirs(OUT + '/tex', exist_ok=True)

ext = None
for k in bpy.context.preferences.addons.keys():
    if k.endswith('witcher3_tools'): ext = k
if ext is None: raise SystemExit('witcher3_tools extension is not enabled')
import importlib
import_entity = importlib.import_module(ext + '.importers.import_entity')
repo_file = importlib.import_module(ext + '.CR2W.common_blender').repo_file

for o in list(bpy.data.objects): bpy.data.objects.remove(o)
t0 = time.time()
path = repo_file(ENT)
if ENT.lower().endswith('.w2mesh'):   # a lone mesh (an item entity whose cooked components the add-on cannot read)
    importlib.import_module(ext + '.importers.import_mesh').import_mesh(path)
    res = None
else:
    res = import_entity.import_entity_file(path, import_apperance=1, selected_appearance_name=APP)
print('w3_export: imported in %.1f s' % (time.time() - t0), flush=True)
bpy.context.view_layer.update()
main = getattr(res, 'main_armature', None)   # None for a static item entity (a held prop) or a lone mesh

# ------------------------------------------------------------------ bones (merge by name)
arms = [o for o in bpy.data.objects if o.type == 'ARMATURE']
def arm_rank(o):
    if o == main: return 0
    if 'CMimicComponent' in o.name: return 1
    if 'Dangle' in o.name: return 2
    return 3
arms.sort(key=lambda o: (arm_rank(o), o.name))
bones = {}
for a in arms:
    for pb in a.pose.bones:
        if pb.name in bones: continue
        M = a.matrix_world @ pb.matrix
        bones[pb.name] = dict(parent=pb.parent.name if pb.parent else None, matrix=[list(r) for r in M],
                              armature=a.name, rank=arm_rank(a))

# ------------------------------------------------------------------ which meshes and materials
def mat_base(m): return str(m.get('witcher3_mat_base', '')).lower() if m else ''
def diffuse_image(m):
    if not m or not m.node_tree: return None
    for name in ('Diffuse', 'Diffusemap'):
        n = m.node_tree.nodes.get(name)
        if n is not None and n.type == 'TEX_IMAGE' and n.image is not None: return n.image
    for n in m.node_tree.nodes:
        if n.type == 'TEX_IMAGE' and n.image is not None and n.image.colorspace_settings.name == 'sRGB': return n.image
    return None

meshes = []
seen_paths = set()
dropped = []
for o in sorted((o for o in bpy.data.objects if o.type == 'MESH'), key=lambda o: o.name):
    mp = str(o.get('witcher_resolved_mesh_path', o.name)).lower()
    if any('shadowmesh' in mat_base(m) for m in o.data.materials):
        dropped.append((o.name, 'shadow mesh')); continue
    if mp in seen_paths:
        dropped.append((o.name, 'duplicate of ' + mp)); continue
    seen_paths.add(mp)
    meshes.append(o)

dg = bpy.context.evaluated_depsgraph_get()
P_all, N_all, UV_all, V_all, MAT_all, PART_all = [], [], [], [], [], []
VPOS = []; WR = []; WC = []; WV = []
gnames = []; gidx = {}
mats = []; matidx = {}
parts = []
voff = 0
for o in meshes:
    ev = o.evaluated_get(dg)
    me = ev.to_mesh()
    me.calc_loop_triangles()
    mw = np.array(o.matrix_world)
    nv = len(me.vertices)
    co = np.empty(nv * 3); me.vertices.foreach_get('co', co); co = co.reshape(-1, 3)
    co = co @ mw[:3, :3].T + mw[:3, 3]
    nt = len(me.loop_triangles)
    tl = np.empty(nt * 3, dtype=np.int64); me.loop_triangles.foreach_get('loops', tl); tl = tl.reshape(-1, 3)
    tv = np.empty(nt * 3, dtype=np.int64); me.loop_triangles.foreach_get('vertices', tv); tv = tv.reshape(-1, 3)
    tm = np.empty(nt, dtype=np.int64); me.loop_triangles.foreach_get('material_index', tm)
    cn = np.empty(len(me.loops) * 3); me.corner_normals.foreach_get('vector', cn); cn = cn.reshape(-1, 3)
    nmat = mw[:3, :3]; cn = cn @ nmat.T; cn /= np.maximum(np.linalg.norm(cn, axis=1), 1e-12)[:, None]
    uvl = o.data.uv_layers[0]
    uv = np.empty(len(me.loops) * 2); me.uv_layers[uvl.name].data.foreach_get('uv', uv); uv = uv.reshape(-1, 2)
    keep_tri = np.ones(nt, bool)
    slot_map = {}
    for si, m in enumerate(o.data.materials):
        used = int((tm == si).sum())
        why = None
        if used == 0: why = 'no faces'
        elif m is None: why = 'no material'
        else:
            img = diffuse_image(m)
            if img is None: why = 'no diffuse texture (overlay)'
            elif max(img.size) <= 16 and not KEEP_PH: why = 'placeholder %dx%d' % tuple(img.size)
        if why:
            keep_tri &= tm != si
            if used: dropped.append((o.name + '/' + (m.name if m else str(si)), why))
            continue
        if m.name not in matidx:
            matidx[m.name] = len(mats)
            img = diffuse_image(m)
            mats.append(dict(name=m.name, base=mat_base(m), part=o.name, object=o.name, slot=si,
                             diffuse=bpy.path.abspath(img.filepath) if img else None,
                             diffuse_size=list(img.size) if img else None, tris=used))
        slot_map[si] = matidx[m.name]
    if not keep_tri.any():
        ev.to_mesh_clear(); dropped.append((o.name, 'no kept faces')); continue
    tl, tv, tm = tl[keep_tri], tv[keep_tri], tm[keep_tri]
    # weights
    gmap = []
    for vg in o.vertex_groups:
        if vg.name not in gidx: gidx[vg.name] = len(gnames); gnames.append(vg.name)
        gmap.append(gidx[vg.name])
    for v in o.data.vertices:
        for g in v.groups:
            if g.weight > 0:
                WR.append(voff + v.index); WC.append(gmap[g.group]); WV.append(g.weight)
    VPOS.append(co)
    V_all.append(tv + voff)
    N_all.append(cn[tl]); UV_all.append(uv[tl])
    MAT_all.append(np.array([slot_map[int(s)] for s in tm]))
    PART_all.append(np.full(len(tv), len(parts)))
    parts.append(dict(object=o.name, mesh=str(o.get('witcher_path', '')), entity=str(o.get('witcher_entity_path', '')),
                      verts=nv, tris=int(len(tv)), vertex_offset=voff,
                      dye={k: o[k] for k in o.keys() if k.startswith('colorShift')}))
    voff += nv
    ev.to_mesh_clear()

np.savez_compressed(OUT + '/mesh.npz', pos=np.concatenate(VPOS), tv=np.concatenate(V_all), cn=np.concatenate(N_all),
                    uv=np.concatenate(UV_all), mat=np.concatenate(MAT_all), part=np.concatenate(PART_all),
                    wr=np.array(WR, np.int64), wc=np.array(WC, np.int64), wv=np.array(WV, np.float32))
print('w3_export: %d parts, %d verts, %d tris, %d materials' % (len(parts), voff, sum(p['tris'] for p in parts), len(mats)), flush=True)

# ------------------------------------------------------------------ bake
def safe(n): return re.sub(r'[^A-Za-z0-9_]+', '_', n)

def colour_socket_rewire(m):
    """Point the material output at an Emission of the colour the add-on's group hands its inner shader.
    Returns an undo function, or None when no colour input was found."""
    nt = m.node_tree
    outn = next(n for n in nt.nodes if n.type == 'OUTPUT_MATERIAL' and n.is_active_output)
    old = outn.inputs['Surface'].links[0].from_socket if outn.inputs['Surface'].is_linked else None
    top = old.node if old is not None else None
    src = None; undo = []
    if top is not None and top.type == 'GROUP' and top.node_tree:
        orig_tree = top.node_tree
        g = orig_tree.copy()
        cand = None
        for l in g.links:   # the colour the group passes to its inner shading group / BSDF
            if l.to_socket.name in ('Diffuse', 'Base Color') and l.to_node.type in ('GROUP', 'BSDF_PRINCIPLED'):
                rank = 0 if l.to_node.type == 'GROUP' and l.to_socket.name == 'Diffuse' else 1 if l.to_node.type == 'BSDF_PRINCIPLED' else 2
                if cand is None or rank < cand[0]: cand = (rank, l.from_socket)
        if cand is not None:
            g.interface.new_socket('BakeColor', in_out='OUTPUT', socket_type='NodeSocketColor')
            go = next(n for n in g.nodes if n.type == 'GROUP_OUTPUT' and n.is_active_output)
            g.links.new(cand[1], go.inputs['BakeColor'])
            top.node_tree = g
            src = top.outputs['BakeColor']
            undo.append(lambda: setattr(top, 'node_tree', orig_tree))
    if src is None:
        d = nt.nodes.get('Diffuse')
        if d is None or d.type != 'TEX_IMAGE': return None
        src = d.outputs['Color']
    em = nt.nodes.new('ShaderNodeEmission'); nt.links.new(src, em.inputs['Color'])
    nt.links.new(em.outputs['Emission'], outn.inputs['Surface'])
    def restore():
        if old is not None: nt.links.new(old, outn.inputs['Surface'])
        nt.nodes.remove(em)
        for u in undo: u()
    return restore

def bake_material_set(objs, mlist, passes):
    """Bake each listed material of the objects (all selected: the add-on shares one material between body pieces, so
    their UV areas must bake into one image together); passes: (kind, cycles bake type). EMIT = colour via emission."""
    sc = bpy.context.scene
    sc.render.engine = 'CYCLES'
    sc.cycles.device = 'CPU'
    sc.cycles.samples = 4
    sc.render.bake.margin = 8
    sc.render.bake.use_selected_to_active = False
    for x in bpy.context.view_layer.objects: x.select_set(False)
    undo_uv = []
    for o in objs:
        o.hide_render = False; o.hide_set(False); o.select_set(True)
        # bake through a UV layer with every triangle moved by whole tiles into 0..1 (W3 tiles and mirrors UVs past
        # 0..1; a Cycles bake writes nothing there). Textures repeat, so the baked texels equal the wrapped original.
        me = o.data
        old_active, old_render = me.uv_layers.active_index, next(i for i, u in enumerate(me.uv_layers) if u.active_render)
        buv = me.uv_layers.new(name='__bakeuv')
        src_uv = me.uv_layers[0]
        uvs = np.empty(len(me.loops) * 2); src_uv.data.foreach_get('uv', uvs); uvs = uvs.reshape(-1, 2)
        me.calc_loop_triangles()
        lt = np.empty(len(me.loop_triangles) * 3, np.int64); me.loop_triangles.foreach_get('loops', lt); lt = lt.reshape(-1, 3)
        shift = np.zeros_like(uvs)
        shift[lt.ravel()] = np.repeat(np.floor(uvs[lt].mean(axis=1)), 3, axis=0)
        buv.data.foreach_set('uv', (uvs - shift).ravel())
        me.uv_layers.active = buv; buv.active_render = True
        undo_uv.append((me, old_active, old_render))
    bpy.context.view_layer.objects.active = objs[0]
    label = objs[0].name + ('' if len(objs) == 1 else ' +%d' % (len(objs) - 1))
    mats_here = []
    for o in objs:
        for m in o.data.materials:
            if m is not None and m.name in mlist and m not in mats_here: mats_here.append(m)
    out = {}
    for kind, btype in passes:
        imgs = {}; restores = []
        for m in mats_here:
            md = mats[matidx[m.name]]
            w, h = md['diffuse_size'] or (1024, 1024)
            s = min(1.0, MAXTEX / max(w, h)); w, h = max(4, int(w * s)), max(4, int(h * s))
            img = bpy.data.images.new('%s_%s' % (m.name, kind), w, h, alpha=False, float_buffer=(kind == 'n'))
            img.colorspace_settings.name = 'sRGB' if kind == 'd' else 'Non-Color'
            if btype == 'EMIT':
                r = colour_socket_rewire(m)
                if r is None: continue
                restores.append(r)
            nd = m.node_tree.nodes.new('ShaderNodeTexImage'); nd.image = img; nd.name = '__bake'
            for n in m.node_tree.nodes: n.select = False
            nd.select = True; m.node_tree.nodes.active = nd
            imgs[m.name] = (img, nd)
        if not imgs: continue
        kw = dict(type=btype, margin=8, use_clear=True)
        if btype == 'DIFFUSE': kw['pass_filter'] = {'COLOR'}
        if btype == 'NORMAL': kw.update(normal_space='TANGENT', normal_r='POS_X', normal_g='POS_Y', normal_b='POS_Z')
        t = time.time()
        bpy.ops.object.bake(**kw)
        for r in restores: r()
        for mn, (img, nd) in imgs.items():
            fn = OUT + '/tex/%s_%s.png' % (safe(mn), kind)
            img.filepath_raw = fn; img.file_format = 'PNG'
            img.save()
            px = np.empty(img.size[0] * img.size[1] * 4, np.float32); img.pixels.foreach_get(px)
            out.setdefault(mn, {})[kind] = os.path.basename(fn)
            out[mn][kind + '_max'] = float(px.reshape(-1, 4)[:, :3].max())
            out[mn][kind + '_p99'] = float(np.percentile(px.reshape(-1, 4)[:, :3].max(axis=1), 99))
            m = bpy.data.materials[mn]; m.node_tree.nodes.remove(nd)
        print('w3_export: baked %s %s (%d materials) %.1f s' % (label, btype, len(imgs), time.time() - t), flush=True)
    for me, old_active, old_render in undo_uv:
        me.uv_layers.remove(me.uv_layers['__bakeuv'])
        me.uv_layers.active_index = old_active; me.uv_layers[old_render].active_render = True
    return out

if BAKE:
    # bake groups: objects joined by any shared kept material
    groups = []
    for o in meshes:
        ml = {m.name for m in o.data.materials if m is not None and m.name in matidx}
        if not ml: continue
        hit = [g for g in groups if g[1] & ml]
        for g in hit: groups.remove(g)
        groups.append(([x for g in hit for x in g[0]] + [o], set().union(ml, *[g[1] for g in hit])))
    for objs, ml in groups:
        files = bake_material_set(objs, ml, (('d', 'DIFFUSE'), ('r', 'ROUGHNESS'), ('n', 'NORMAL')))
        black = {mn for mn, f in files.items() if f.get('d_max', 1) < 0.02}
        if EMIT_DARK:   # metals: Cycles' diffuse colour pass of a metallic surface is black; bake the colour instead
            for mn, f in files.items():
                img = diffuse_image(bpy.data.materials[mn])
                if img is None or 'd_p99' not in f: continue
                sp = np.empty(img.size[0] * img.size[1] * 4, np.float32); img.pixels.foreach_get(sp)
                if f['d_p99'] < 0.5 * float(np.percentile(sp.reshape(-1, 4)[:, :3].max(axis=1), 99)): black.add(mn)
        if black:   # shaders whose colour is not a plain diffuse closure (hair, eyes): bake it through an emission
            bobjs = [o for o in objs if any(m is not None and m.name in black for m in o.data.materials)]
            for mn, f in bake_material_set(bobjs, black, (('d', 'EMIT'),)).items():
                files[mn].update(f); files[mn]['d_via'] = 'emission'
        for mn, f in files.items(): mats[matidx[mn]]['baked'] = f
    # alpha: the source diffuse alpha (same UV as the bake target)
    for md in mats:
        if not md['diffuse']: continue
        img = bpy.data.images.load(md['diffuse'], check_existing=True)
        w, h = img.size
        px = np.empty(w * h * 4, np.float32); img.pixels.foreach_get(px); a = px.reshape(h, w, 4)[..., 3]
        md['alpha_min'] = float(a.min()); md['alpha_mean'] = float(a.mean())
        if a.min() < 0.98:
            ai = bpy.data.images.new(md['name'] + '_a', w, h, alpha=False)
            ai.colorspace_settings.name = 'Non-Color'
            q = np.repeat(a[..., None], 4, axis=2); q[..., 3] = 1
            ai.pixels.foreach_set(q.ravel())
            fn = OUT + '/tex/%s_a.png' % safe(md['name']); ai.filepath_raw = fn; ai.file_format = 'PNG'; ai.save()
            md.setdefault('baked', {})['a'] = os.path.basename(fn)

json.dump(dict(entity=ENT, appearance=APP, main_armature=main.name if main else None,
               rig=str(main.get('witcher_path', '')) if main else '',
               units='metres, W3 world: Z up, character faces +Y', parts=parts, materials=mats, groups=gnames,
               bones=bones, dropped=dropped), open(OUT + '/mesh.json', 'w'), indent=1)
ANIMS = opt('--anims')
if ANIMS:
    aset, _, wanted = ANIMS.partition(':')
    import_anims = importlib.import_module(ext + '.importers.import_anims')
    rig = str(main.get('witcher_path', ''))
    dc_anims = importlib.import_module(ext + '.CR2W.dc_anims')
    aset_file = repo_file(aset.replace('/', chr(92))); rig_file = repo_file(rig) if rig else None
    S_ = import_anims.import_w3_animSet(aset_file, rig_file or False)   # names only; each clip is decoded below
    fps = float(opt('--anim-fps', 30))
    names = [b.name for b in main.data.bones]
    clips = {}; info = []
    for e in S_.animations:
        nm = e.animation.name
        if wanted and nm not in wanted.split(','): continue
        one = dc_anims.load_bin_anims_single(aset_file, nm, rig_file)   # the clip with its bone tracks
        e = next(x for x in one.animations if x.animation.name == nm)
        if main.animation_data: main.animation_data.action = None
        for pb in main.pose.bones:   # a bone the clip has no track for stays at rest, not at the last clip's pose
            pb.location = (0, 0, 0); pb.rotation_quaternion = (1, 0, 0, 0); pb.rotation_euler = (0, 0, 0); pb.scale = (1, 1, 1)
        import_anims.import_anim(bpy.context, 'from_list', e, use_NLA=False, override_select=main)
        act = main.animation_data.action if main.animation_data else None
        if act is None: print('w3_export: clip %s did not import' % nm); continue
        f0, f1 = act.frame_range
        sc = bpy.context.scene; src_fps = sc.render.fps / sc.render.fps_base
        dur = float(getattr(e.animation, 'duration', 0) or (f1 - f0) / src_fps)
        n = max(2, int(round(dur * fps)) + 1)
        mats_ = np.empty((n, len(names), 4, 4))
        for k in range(n):
            t = f0 + (f1 - f0) * k / (n - 1)
            sc.frame_set(int(math.floor(t)), subframe=t - math.floor(t))
            for bi, bn in enumerate(names):
                mats_[k, bi] = np.array(main.matrix_world @ main.pose.bones[bn].matrix)
        clips[nm] = mats_; info.append(dict(name=nm, frames=n, duration=dur, fps=fps, action_range=[f0, f1]))
        print('w3_export: clip %s %d frames (%.3f s)' % (nm, n, dur), flush=True)
    np.savez_compressed(OUT + '/anims.npz', **clips)
    json.dump(dict(set=aset, bones=names, clips=info), open(OUT + '/anims.json', 'w'), indent=1)
    if main.animation_data: main.animation_data.action = None
    bpy.context.scene.frame_set(0)

if '--save-blend' in argv:
    bpy.ops.wm.save_as_mainfile(filepath=OUT + '/import.blend')
print('w3_export: done %.1f s' % (time.time() - t0), flush=True)
