"""Witcher 3 held props (w3_export.py on item entities) -> static MD3 models in one pack, with BC7 textures.

python -I tools/w3chars/make_props.py <exports dir> <out.pk3> [--root models/w3props] [--max-size 512] [--png-only]
    [--only tag,tag]

<exports dir> holds one w3_export.py output per item entity (<tag>/mesh.json, mesh.npz, tex/), run with an empty
appearance on the item's .w2ent (no armature: w3_export keeps the meshes in the entity's own frame). Each <tag> becomes
<root>/<tag>/model.md3 with its textures beside it and one shader per material in shaders/w3props.shader (stock stages)
and shaders/w3props.mtr (PBR stages: normalMap, ormsMap), like make_pack.py's cloth family.

Frame and units: the MD3's axes and origin are the item entity's own frame, which is the frame W3 attaches to the
holder's slot bone (r_weapon / l_weapon, or r_hand for a few): model X, Y, Z = the slot bone's X, Y, Z, no turn,
x 37.5 u/m (source scale). Placing the model at a hand needs the slot bone's frame relative to the hand bolt
(w3_grips.py measures it from the job clips; the caller's props.json carries it).

MD3 conventions (as build_w3.py's GLM): triangles reverse Blender's CCW order, v = 1 - v, one frame, no tags, at most
4000 vertices per surface (a material splits into more surfaces past that). Materials whose triangles form an open
sheet (5% or more of their edges, positions welded, on one triangle only: paper, cloth, bristle cards) draw two-sided;
the alpha is the source diffuse alpha where it cuts out (min under 0.5: alpha test). Writes <out>.png.pk3, then
tools/characters/pack_dds_convert.py --prefix <root>/ (BC7 / BC1 beside each PNG, PNG dropped from <out.pk3>), and
<out>.json (per tag: surfaces, vertices, triangles, bounds in units, materials and their sizes).
"""
import sys, os, io, json, math, struct, zipfile, subprocess, collections
import numpy as np
from PIL import Image

args = sys.argv[1:]
def opt(n, d=None):
    if n in args:
        i = args.index(n); v = args[i + 1]; del args[i:i + 2]; return v
    return d
ROOT = opt('--root', 'models/w3props').strip('/')
MAXS = int(opt('--max-size', 512))
ONLY = opt('--only')
PNG_ONLY = '--png-only' in args
if PNG_ONLY: args.remove('--png-only')
EXPS, OUTPK3 = args[:2]
S = 37.5
MAXV = 4000

def pow2(n): return min(MAXS, 1 << max(2, int(round(math.log2(max(4, n))))))

def enc_normal(n):
    x, y, z = n
    l = math.sqrt(x * x + y * y + z * z)
    if l == 0: return 0
    x, y, z = x / l, y / l, z / l
    if abs(x) < 1e-9 and abs(y) < 1e-9: return 0 if z > 0 else (128 << 8)
    lng = int(round(math.acos(max(-1.0, min(1.0, z))) * 255 / (2 * math.pi))) & 0xFF
    lat = int(round(math.atan2(y, x) * 255 / (2 * math.pi))) & 0xFF
    return (lat << 8) | lng

def write_md3(name, surfaces):
    """surfaces: [(surface name, shader, verts (n,3) units, normals (n,3), uv (n,2) md3 convention, tris (m,3))]"""
    allv = np.concatenate([s[2] for s in surfaces])
    lo, hi = allv.min(0), allv.max(0)
    assert np.abs(allv).max() < 511, 'model past the MD3 range'
    frame = struct.pack('<3f3f3ff16s', *lo, *hi, 0, 0, 0, float(np.linalg.norm(allv, axis=1).max()), b'frame0')
    sblobs = []
    for sn, sh, v, nrm, uv, tri in surfaces:
        nv, nt = len(v), len(tri)
        assert nv <= 4096 and nt <= 8192
        hdr = 108
        o_sh = hdr; o_tri = o_sh + 68; o_st = o_tri + 12 * nt; o_xyz = o_st + 8 * nv; o_end = o_xyz + 8 * nv
        b = struct.pack('<4s64siiiiiiiiii', b'IDP3', sn.encode()[:63], 0, 1, 1, nv, nt, o_tri, o_sh, o_st, o_xyz, o_end)
        b += struct.pack('<64si', sh.encode()[:63], 0)
        b += np.asarray(tri, '<i4').tobytes()
        b += np.asarray(uv, '<f4').tobytes()
        q = np.clip(np.round(np.asarray(v) * 64.0), -32768, 32767).astype('<i2')
        nn = np.array([enc_normal(x) for x in nrm], '<u2').astype('<i2')
        b += np.concatenate([q, nn[:, None]], axis=1).astype('<i2').tobytes()
        assert len(b) == o_end
        sblobs.append(b)
    o_frames = 108; o_tags = o_frames + len(frame); o_surf = o_tags; o_end = o_surf + sum(len(b) for b in sblobs)
    head = struct.pack('<4si64siiiiiiiii', b'IDP3', 15, name.encode()[:63], 0, 1, 0, len(sblobs), 0,
                       o_frames, o_tags, o_surf, o_end)
    return head + frame + b''.join(sblobs), lo, hi

def open_sheet(tris):
    e = collections.Counter()
    for a, b, c in tris:
        for x, y in ((a, b), (b, c), (c, a)): e[(min(x, y), max(x, y))] += 1
    one = sum(1 for k, n in e.items() if n == 1)
    return one / max(1, len(e))

files = {}
def put(n, img):
    b = io.BytesIO(); img.save(b, 'PNG'); files[n] = b.getvalue()

shader_txt, mtr_txt, report = [], [], {}
tags = sorted(d for d in os.listdir(EXPS) if os.path.exists(os.path.join(EXPS, d, 'mesh.json')))
if ONLY: tags = [t for t in tags if t in ONLY.split(',')]
for tag in tags:
    E = os.path.join(EXPS, tag)
    meta = json.load(open(os.path.join(E, 'mesh.json')))
    z = np.load(os.path.join(E, 'mesh.npz'))
    pos = z['pos'] * S; tv = z['tv']; cn = z['cn']; uv = z['uv']; mat = z['mat']
    D = '%s/%s/' % (ROOT, tag)
    surfaces = []; rep_m = {}
    for mi, md in enumerate(meta['materials']):
        sel = np.nonzero(mat == mi)[0]
        if not len(sel): continue
        key = '%s_%d' % (tag, mi)
        bk = md.get('baked', {})
        d = Image.open(os.path.join(E, 'tex', bk['d'])).convert('RGB'); w, h = pow2(d.size[0]), pow2(d.size[1])
        if d.size != (w, h): d = d.resize((w, h), Image.LANCZOS)
        alpha = None
        if 'a' in bk and md.get('alpha_min', 1) < 0.5:
            alpha = Image.open(os.path.join(E, 'tex', bk['a'])).convert('L').resize((w, h), Image.LANCZOS)
            d = d.copy(); d.putalpha(alpha)
        put(D + key + '.png', d)
        n = Image.open(os.path.join(E, 'tex', bk['n'])).convert('RGB')
        if n.size != (w, h): n = n.resize((w, h), Image.LANCZOS)
        put(D + key + '_n.png', n)
        r = np.asarray(Image.open(os.path.join(E, 'tex', bk['r'])).convert('L').resize((w, h), Image.LANCZOS))
        put(D + key + '_orms.png', Image.fromarray(np.stack([np.full_like(r, 255), r, np.zeros_like(r), np.full_like(r, 128)], -1)))
        # corners -> unique (position, normal, uv) vertices
        keymap = {}; V, N, U, T = [], [], [], []
        chunks = []
        for t in sel:
            idx = []
            for c in range(3):
                vi = int(tv[t, c]); u = (round(float(uv[t, c, 0]), 6), round(float(1 - uv[t, c, 1]), 6))
                nn = tuple(np.round(cn[t, c], 4))
                k = (vi, nn, u)
                if k not in keymap:
                    keymap[k] = len(V); V.append(pos[vi]); N.append(cn[t, c]); U.append(u)
                idx.append(keymap[k])
            T.append((idx[2], idx[1], idx[0]))
            if len(V) > MAXV - 3:   # start a new surface
                chunks.append((V, N, U, T)); keymap = {}; V, N, U, T = [], [], [], []
        if T: chunks.append((V, N, U, T))
        q = np.unique(np.round(pos / 0.01).astype(np.int64), axis=0, return_inverse=True)[1].ravel()   # welded at 0.01 u
        sheet = open_sheet([(int(q[tv[t, 0]]), int(q[tv[t, 1]]), int(q[tv[t, 2]])) for t in sel])
        two = sheet >= 0.05
        cut = alpha is not None
        for k, (V, N, U, T) in enumerate(chunks):
            surfaces.append(('%s%s' % (key, '' if k == 0 else '_%d' % k), D + key, np.array(V), np.array(N), np.array(U), np.array(T)))
        head = '%s%s\n{\n' % (D, key) + ('\tcull none\n' if two else '')
        base = '\t\tmap %s%s\n' % (D, key) + ('\t\talphaFunc GE128\n\t\tdepthWrite\n' if cut else '')
        shader_txt.append(head + '\t{\n' + base + '\t\trgbGen lightingDiffuse\n\t}\n}\n')
        mtr_txt.append(head + '\t{\n' + base + '\t\tnormalMap %s%s_n\n\t\tormsMap %s%s_orms\n' % (D, key, D, key) +
                       '\t\trgbGen lightingDiffuse\n\t}\n}\n')
        rep_m[key] = dict(source=md['name'], graph=md['base'], diffuse=md.get('diffuse'), size=[w, h], alpha=cut,
                          two_sided=two, open_edges=round(sheet, 3), tris=int(len(sel)))
    if not surfaces:
        report[tag] = dict(error='no surfaces'); continue
    blob, lo, hi = write_md3(D + 'model.md3', surfaces)
    files[D + 'model.md3'] = blob
    report[tag] = dict(model=D + 'model.md3', entity=meta['entity'], meshes=[p['mesh'] for p in meta['parts']],
                       surfaces=len(surfaces), verts=int(sum(len(s[2]) for s in surfaces)),
                       tris=int(sum(len(s[5]) for s in surfaces)), bounds=[lo.round(2).tolist(), hi.round(2).tolist()],
                       materials=rep_m, dropped=meta.get('dropped', []))
    print('%s: %d surfaces, %d tris, size %s u' % (tag, len(surfaces), report[tag]['tris'], (hi - lo).round(1).tolist()))
files['shaders/w3props.shader'] = '\n'.join(shader_txt).encode()
files['shaders/w3props.mtr'] = '\n'.join(mtr_txt).encode()

os.makedirs(os.path.dirname(os.path.abspath(OUTPK3)), exist_ok=True)
PNGPK3 = os.path.splitext(OUTPK3)[0] + '.png.pk3'
with zipfile.ZipFile(PNGPK3, 'w') as zf:
    for n in sorted(files): zf.writestr(n, files[n], compress_type=zipfile.ZIP_DEFLATED)
if not PNG_ONLY:
    tool = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'characters', 'pack_dds_convert.py')
    ddspk3 = os.path.splitext(OUTPK3)[0] + '.dds.pk3'
    subprocess.run([sys.executable, '-I', tool, PNGPK3, ddspk3, '--prefix', ROOT + '/',
                    '--report', os.path.splitext(OUTPK3)[0] + '.dds.json'], check=True)
    with zipfile.ZipFile(ddspk3) as zi, zipfile.ZipFile(OUTPK3, 'w') as zo:
        names = set(zi.namelist())
        for info in zi.infolist():
            nm = info.filename
            if nm.lower().endswith('.png') and os.path.splitext(nm)[0] + '.dds' in names: continue
            zo.writestr(info, zi.read(nm))
    os.remove(ddspk3)
out = OUTPK3 if not PNG_ONLY else PNGPK3
json.dump(dict(pack=os.path.abspath(out), root=ROOT, units_per_metre=S, max_size=MAXS, props=report,
               bytes=os.path.getsize(out)), open(os.path.splitext(OUTPK3)[0] + '.json', 'w'), indent=1)
print('%s: %d props, %.1f MB' % (out, sum(1 for r in report.values() if 'model' in r), os.path.getsize(out) / 1e6))
