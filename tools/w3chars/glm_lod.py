"""Distance detail levels for a single-LOD GLM: LOD 0 is kept byte for byte and each lower LOD is the drawn surfaces
welded into one body, decimated (Blender collapse, which keeps open edges and interpolates UVs and weights), then split
back into the same surfaces. Tag and hidden surfaces are copied unchanged into every LOD, so bolts and the hierarchy do
not move. The renderer picks the LOD from the character's projected size (tr_ghoul2.cpp G2_ComputeLOD).

blender -b -noaudio --python tools/w3chars/glm_lod.py -- <in.glm> <out.glm> [--ratios 0.4,0.15] [--report out.json]

Each lower-LOD vertex takes its normal from the nearest LOD 0 vertex of the same surface. Triangles with no area in
position or UV are dropped (a zero UV area gives a NaN tangent, which draws black).
"""
import bpy, bmesh, sys, os, struct, json
import numpy as np
from mathutils import kdtree

argv = sys.argv[sys.argv.index('--') + 1:]
def opt(n, d=None):
    if n in argv:
        i = argv.index(n); v = argv[i + 1]; del argv[i:i + 2]; return v
    return d
RATIOS = [float(x) for x in opt('--ratios', '0.4,0.15').split(',')]
REPORT = opt('--report')
SRC, DST = argv[:2]
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'cloth', 'pipeline', 'model'))
import jka

raw = open(SRC, 'rb').read()
g = jka.read_glm(SRC)
assert len(g['lods']) == 1, 'already has %d LODs' % len(g['lods'])
surfs, lod0 = g['surfaces'], g['lods'][0]
nsurf = len(surfs)
drawn = [i for i, s in enumerate(surfs) if not (s['flags'] & 3) and len(lod0[i]['tris']) > 1]

# ------------------------------------------------------------------ LOD 0 as one Blender body
co, uv, faces, fmat, vsurf, vbones, vweights = [], [], [], [], [], [], []
for si in drawn:
    L = lod0[si]; base = len(co)
    for v in L['verts']:
        co.append(v['co']); uv.append(v['uv']); vsurf.append(si)
        vbones.append([L['brefs'][b] for b in v['b']]); vweights.append(v['w'])
    for t in L['tris']:
        faces.append((base + t[0], base + t[1], base + t[2])); fmat.append(si)

def build_object():
    me = bpy.data.meshes.new('body')
    me.from_pydata(co, [], faces)
    me.update()
    for p, m in zip(me.polygons, fmat): p.material_index = m
    ul = me.uv_layers.new(name='UV')
    loops_v = np.zeros(len(me.loops), np.int32); me.loops.foreach_get('vertex_index', loops_v)
    uva = np.array(uv, np.float64)[loops_v].ravel()
    ul.data.foreach_set('uv', uva)
    ob = bpy.data.objects.new('body', me)
    bpy.context.scene.collection.objects.link(ob)
    for _ in range(max(drawn) + 1): ob.data.materials.append(None)   # material_index needs slots
    groups = {}
    for vi, (bs, ws) in enumerate(zip(vbones, vweights)):
        for b, w in zip(bs, ws):
            if w <= 0: continue
            if b not in groups: groups[b] = ob.vertex_groups.new(name=str(b))
            groups[b].add([vi], w, 'ADD')
    return ob

def weld(ob):
    bm = bmesh.new(); bm.from_mesh(ob.data)
    n0 = len(bm.verts)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-4)
    n1 = len(bm.verts)
    bm.to_mesh(ob.data); bm.free()
    return n0, n1

# nearest LOD 0 vertex per surface, for normals
trees = {}
for si in drawn:
    vs = lod0[si]['verts']; t = kdtree.KDTree(len(vs))
    for k, v in enumerate(vs): t.insert(v['co'], k)
    t.balance(); trees[si] = t

def lod_surfaces(ob):
    """Read the decimated body back as GLM surfaces (verts keyed by vertex, UV and surface)."""
    me = ob.data
    names = {vg.index: int(vg.name) for vg in ob.vertex_groups}
    ul = me.uv_layers[0].data
    out = {si: dict(verts=[], tris=[], key={}) for si in drawn}
    dropped = 0
    for p in me.polygons:
        assert p.loop_total == 3
        si = p.material_index
        if si not in out: dropped += 1; continue
        P = [np.array(me.vertices[me.loops[l].vertex_index].co) for l in p.loop_indices]
        U = [np.array(ul[l].uv) for l in p.loop_indices]
        if np.linalg.norm(np.cross(P[1] - P[0], P[2] - P[0])) < 1e-6 or \
           abs((U[1][0] - U[0][0]) * (U[2][1] - U[0][1]) - (U[2][0] - U[0][0]) * (U[1][1] - U[0][1])) < 1e-12:
            dropped += 1; continue
        S = out[si]; tri = []
        for l in p.loop_indices:
            vi = me.loops[l].vertex_index; u = tuple(round(x, 6) for x in ul[l].uv)
            k = (vi, u)
            if k not in S['key']:
                v = me.vertices[vi]
                gw = sorted(((g_.weight, names[g_.group]) for g_ in v.groups if g_.weight > 0), reverse=True)[:4]
                if not gw: raise SystemExit('vertex %d has no weights' % vi)
                tot = sum(w for w, _ in gw); gw = [(w / tot, b) for w, b in gw]
                gw = [(w, b) for w, b in gw if w * 1023 >= 1] or gw[:1]
                tot = sum(w for w, _ in gw)
                _, ni, _ = trees[si].find(v.co)
                S['key'][k] = len(S['verts'])
                S['verts'].append(dict(co=tuple(v.co), n=lod0[si]['verts'][ni]['n'], uv=u,
                                       gb=[b for _, b in gw], w=[w / tot for w, _ in gw]))
            tri.append(S['key'][k])
        S['tris'].append(tuple(tri))
    return out, dropped

# ------------------------------------------------------------------ GLM surface blobs
def surf_blob(si, S):
    brefs = sorted({b for v in S['verts'] for b in v['gb']})
    assert len(brefs) <= 32, 'surface %s needs %d bones' % (surfs[si]['name'], len(brefs))
    loc = {b: i for i, b in enumerate(brefs)}
    nv, nt, nb = len(S['verts']), len(S['tris']), len(brefs)
    ofst = 40; ofsv = ofst + 12 * nt; ofsb = ofsv + 40 * nv; end = ofsb + 4 * nb
    b = struct.pack('10i', 0, si, 0, nv, ofsv, nt, ofst, nb, ofsb, end)
    b += b''.join(struct.pack('3i', *t) for t in S['tris'])
    vb = bytearray()
    for v in S['verts']:
        nw = len(v['w']); packed = (nw - 1) << 30; ws = [0, 0, 0, 0]
        iw = [int(round(x * 1023)) for x in v['w']]
        iw[-1] = 1023 - sum(iw[:-1]) if nw > 1 else 1023
        for k in range(nw):
            ws[k] = iw[k] & 255; packed |= ((iw[k] >> 8) & 3) << (20 + 2 * k); packed |= (loc[v['gb'][k]] & 31) << (5 * k)
        vb += struct.pack('6fI4B', *v['n'], *v['co'], packed, *ws)
    for v in S['verts']: vb += struct.pack('2f', *v['uv'])
    b += bytes(vb) + struct.pack('%di' % nb, *brefs)
    assert len(b) == end
    return b

# raw LOD 0 surface blobs (copied for tags and hidden surfaces)
ident, ver, name, anim, _, nbones, nlod, ofslod, nsurf_, ofshier, ofsend = struct.unpack_from('4si64s64s7i', raw, 0)
lod0_end, = struct.unpack_from('i', raw, ofslod)
lod0_offs = struct.unpack_from('%di' % nsurf, raw, ofslod + 4)
raw_surf = []
for si, o in enumerate(lod0_offs):
    sp = ofslod + 4 + o
    send = struct.unpack_from('10i', raw, sp)[9]
    raw_surf.append(raw[sp:sp + send])
assert ofslod + lod0_end == ofsend == len(raw)

report = dict(src=SRC, ratios=RATIOS, lods=[dict(tris=sum(len(lod0[i]['tris']) for i in drawn),
              verts=sum(len(lod0[i]['verts']) for i in drawn))])
lod_blobs = []
for r in RATIOS:
    for o in list(bpy.data.objects): bpy.data.objects.remove(o)
    ob = build_object()
    n0, n1 = weld(ob)
    bpy.context.view_layer.objects.active = ob; ob.select_set(True)
    m = ob.modifiers.new('dec', 'DECIMATE'); m.decimate_type = 'COLLAPSE'; m.ratio = r; m.use_collapse_triangulate = True
    bpy.ops.object.modifier_apply(modifier=m.name)
    out, dropped = lod_surfaces(ob)
    blobs = [surf_blob(si, out[si]) if si in out and out[si]['tris'] else raw_surf[si] for si in range(nsurf)]
    lod_blobs.append(blobs)
    report['lods'].append(dict(ratio=r, welded=[n0, n1], dropped=dropped,
                               tris=sum(len(out[i]['tris']) for i in drawn), verts=sum(len(out[i]['verts']) for i in drawn),
                               surfaces={surfs[i]['name']: len(out[i]['tris']) for i in drawn}))
    empty = [surfs[i]['name'] for i in drawn if not out[i]['tris']]
    if empty: print('glm_lod: WARNING LOD %.2f left surfaces empty (LOD 0 copied): %s' % (r, empty), flush=True)

# ------------------------------------------------------------------ splice: LOD 0 bytes, then the new LODs
outb = bytearray(raw)
for blobs in lod_blobs:
    lstart = len(outb)
    offs = []; o = 4 * nsurf
    for b in blobs: offs.append(o); o += len(b)
    outb += struct.pack('i', 4 + o) + struct.pack('%di' % nsurf, *offs)
    for b in blobs:
        s = len(outb); outb += b
        struct.pack_into('i', outb, s + 8, -s)   # ofsHeader: back to the file start
struct.pack_into('i', outb, 4 + 4 + 128 + 8, 1 + len(lod_blobs))   # numLODs
struct.pack_into('i', outb, 4 + 4 + 128 + 24, len(outb))           # ofsEnd
open(DST, 'wb').write(bytes(outb))

# check: LOD 0 identical, every LOD readable with the same surface count
chk = jka.read_glm(DST)
assert bytes(outb[:len(raw)])[164:] == raw[164:] and len(chk['lods']) == 1 + len(lod_blobs)
for li, L in enumerate(chk['lods']):
    assert len(L) == nsurf
    for si in range(nsurf):
        if si not in drawn: assert L[si]['tris'] == lod0[si]['tris'] and len(L[si]['verts']) == len(lod0[si]['verts'])
print('glm_lod: %s -> %s, tris %s' % (SRC, DST, [l['tris'] for l in report['lods']]), flush=True)
if REPORT: json.dump(report, open(REPORT, 'w'), indent=1)
