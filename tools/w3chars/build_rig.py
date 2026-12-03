"""W3 export of a non-humanoid rig (w3_export.py --anims) -> GLM + its own GLA carrying the game's clips.

python -I tools/w3chars/build_rig.py <export dir> <model> <out dir> [--root models/w3critters] [--clips a,b,...]
    [--ground]

For critters (flock birds: Root, Trajectory, body, r_wing, l_wing) and the town animals (dog, cat, pig, horse). The
skeleton is the W3 main armature as it is, so nothing is retargeted: each frame's skin matrix is F = G(f) B^-1 (G the
bone's world matrix in that frame, B its bind matrix), stored as the Ghoul2 parent-relative pool entries
A_child = F_parent^-1 F_child. Same space as the player converts: turned 180 deg about Z (W3 faces +Y, the GLM -Y),
37.5 u/m, source scale (the game scales each boid by its species' random factor at spawn; do that at run time).

--root: the model folder's parent. models/w3critters (birds): GLM models/w3critters/<model>/model.glm, GLA
models/w3critters/<model>.gla. models/players (town animals, laid out like the townsfolk): GLM
models/players/<model>/model.glm, GLA models/players/<model>/<model>.gla (not players/_humanoid/: the game treats a
GLA there as a humanoid's). --clips: the clips the GLA carries, in this order (default every exported clip).
--ground: shift each clip on the ground so its Trajectory bone starts where the bind's does (W3 moves the entity with
the Trajectory; a job clip may stand the body away from its origin), as w3_clips.py does for people.

A surface whose triangles reach more than 32 bones (the GLM vertex packs 5-bit bone references) or 4800 vertices (the
renderer refuses more than 10000 on a surface, and its stencil shadows need twice a surface's vertices) is split
into parts.
Skin weights on bones with no track (the horse's mane dangles) go to the nearest animated ancestor. A clip loops when its last frame matches its first on every bone that moves the mesh (rotation 0.01, translation 5 mm); its closing frame
is then dropped.

Writes <out>/model.glm, <out>/<model>.gla, <out>/<model>.frames (clip, first frame, frame count, loops) and
<out>/clips.frames (clip, first, end exclusive, frames, loops, seconds: the townsfolk table; misc_model_ghoul2
"frames" and the director play at 20 fps), skin.json, build_report.json (bones, clips with their closure and root
shift, extent, surfaces).
"""
import sys, os, json, re, collections
from pathlib import Path
import numpy as np
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[0] / 'cloth' / 'pipeline' / 'model'))
sys.path.insert(0, str(HERE.parents[0] / 'cloth' / 'pipeline' / 'skeleton'))
import jka, jkagla

args = sys.argv[1:]
def opt(n, d=None):
    if n in args:
        i = args.index(n); v = args[i + 1]; del args[i:i + 2]; return v
    return d
ROOT = opt('--root', 'models/w3critters'); CLIPS = opt('--clips')
GROUND = '--ground' in args
if GROUND: args.remove('--ground')
EXP, MODEL, OUT = args[:3]
MDIR = '%s/%s' % (ROOT, MODEL)                                             # model folder: GLM, skin, textures
GLANAME = MDIR if ROOT == 'models/w3critters' else MDIR + '/' + MODEL   # GLA path without .gla
os.makedirs(OUT, exist_ok=True)
S = 37.5; TURN = np.diag([-1.0, -1.0, 1.0])
z = np.load(os.path.join(EXP, 'mesh.npz')); meta = json.load(open(os.path.join(EXP, 'mesh.json')))
an = json.load(open(os.path.join(EXP, 'anims.json'))); A = np.load(os.path.join(EXP, 'anims.npz'))
names = an['bones']; NI = {n: i for i, n in enumerate(names)}
parent = [NI.get(meta['bones'][n]['parent'], -1) for n in names]
for i, p in enumerate(parent): assert p < i, 'bones must come parents first'

def conv(M):   # W3 world 4x4 (metres) -> JKA rigid 4x4 (units)
    M = np.asarray(M, float); out = np.eye(4) if M.ndim == 2 else np.tile(np.eye(4), M.shape[:-2] + (1, 1))
    out[..., :3, :3] = TURN @ M[..., :3, :3] @ TURN.T; out[..., :3, 3] = (M[..., :3, 3] @ TURN.T) * S
    return out
Bw = conv(np.array([meta['bones'][n]['matrix'] for n in names]))
Binv = np.linalg.inv(Bw)

# ------------------------------------------------------------------ frames
want = CLIPS.split(',') if CLIPS else [c['name'] for c in an['clips']]
byname = {c['name']: c for c in an['clips']}
miss = [n for n in want if n not in byname]
if miss: raise SystemExit('clips not in the export: %s' % miss)
G0w = np.array([meta['bones'][n]['matrix'] for n in names])   # W3 bind, metres
def mover(n):   # a bone with no track (the horse's mane dangles) moves with its nearest animated ancestor
    while n and n not in NI: n = meta['bones'].get(n, {}).get('parent')
    return n
used_groups = np.unique(z['wc'][z['wv'] > 0])
DRIVEN = sorted({NI[mover(meta['groups'][g])] for g in used_groups if mover(meta['groups'][g])}) or list(range(len(names)))
clips = []; Fs = []
for nm in want:
    c = byname[nm]; Gm = np.array(A[nm], float)
    shift = None
    if GROUND and 'Trajectory' in NI:
        off = Gm[0, NI['Trajectory'], :2, 3] - G0w[NI['Trajectory'], :2, 3]
        Gm[:, :, :2, 3] -= off; shift = [round(float(x), 3) for x in off]
    d = Gm[0][DRIVEN] - Gm[-1][DRIVEN]   # closes on the bones that move the mesh (a cat's idle turns its Root back)
    rot_c, tr_c = float(np.abs(d[:, :3, :3]).max()), float(np.abs(d[:, :3, 3]).max())
    loops = bool(rot_c < 0.01 and tr_c < 0.005) and len(Gm) > 2
    G = conv(Gm)
    if loops: G = G[:-1]
    F = G @ Binv[None]
    first = sum(len(f) for f in Fs)
    clips.append(dict(name=nm, first=first, end=first + len(F), frames=len(F), loops=loops,
                      seconds=round(len(F) / 20.0, 3), source_seconds=c['duration'],
                      closure_rot=round(rot_c, 4), closure_m=round(tr_c, 4), root_shift_m=shift))
    Fs.append(F)
F = np.concatenate(Fs)                       # (nfr, nb, 4, 4) skin matrices
Aloc = F.copy()
for i, p in enumerate(parent):
    if p >= 0: Aloc[:, i] = np.linalg.inv(F[:, p]) @ F[:, i]
pool_all = jkagla.encode(Aloc[:, :, :3, :].reshape(-1, 3, 4))
pool, inv = np.unique(pool_all, axis=0, return_inverse=True)
idx = inv.reshape(F.shape[:2]).astype(np.int64)
kids = collections.defaultdict(list)
for i, p in enumerate(parent):
    if p >= 0: kids[p].append(i)
bones = [dict(name=n, flags=0, parent=parent[i], base=Bw[i][:3, :], baseinv=Binv[i][:3, :], children=kids[i])
         for i, n in enumerate(names)]
jkagla.write(os.path.join(OUT, MODEL + '.gla'), GLANAME, 1.0, bones, idx, pool)
with open(os.path.join(OUT, MODEL + '.frames'), 'w') as f:
    f.write('// clip  first  count  loops   (frames for misc_model_ghoul2 "frames": first first+count-1; 20 fps)\n')
    for c in clips: f.write('%-12s %4d %4d %d\n' % (c['name'], c['first'], c['frames'], c['loops']))
with open(os.path.join(OUT, 'clips.frames'), 'w') as f:
    f.write('// clip  first  end(exclusive)  frames  loops  seconds   (20 fps; director: frames <first> <end>)\n')
    for c in clips:
        f.write('%-62s %6d %6d %5d %d %7.2f\n' % (c['name'], c['first'], c['end'], c['frames'], c['loops'], c['seconds']))

# ------------------------------------------------------------------ mesh
POS = (z['pos'] @ TURN.T) * S; TV = z['tv']; CN = z['cn'] @ TURN.T; UV = z['uv']; MAT = z['mat']
GN = meta['groups']
g2b = np.array([NI.get(mover(n), -1) for n in GN])
moved = {n: mover(n) for n in GN if n not in NI and mover(n)}
wr, wc, wv = z['wr'], z['wc'], z['wv'].astype(float)
ok = g2b[wc] >= 0
unknown = sorted({GN[c] for c in wc[~ok]})
VW = collections.defaultdict(dict)
for r, b, w in zip(wr[ok], g2b[wc[ok]], wv[ok]): VW[int(r)][int(b)] = VW[int(r)].get(int(b), 0) + float(w)
root = NI.get('body', 0)
def weights(v):
    d = VW.get(v) or {root: 1.0}
    it = sorted(d.items(), key=lambda x: -x[1])[:4]; s = sum(w for _, w in it)
    return [(b, w / s) for b, w in it]
mkeys = []
for m in meta['materials']:
    k = re.sub(r'[^a-z0-9_]', '', re.sub(r'_lod\d*$', '', m['object']).lower())[:20] + 'm%d' % m['slot']
    mkeys.append(k)
surfs = []; skin = {}
def tri_bones(t): return {b for c in range(3) for b, _ in weights(int(TV[t, c]))}
def tri_keys(t): return {(int(TV[t, c]), round(float(UV[t, c, 0]), 6), round(float(1 - UV[t, c, 1]), 6),
                          tuple(np.round(CN[t, c], 3))) for c in range(3)}
MAXV = 4800   # R_LoadMDXM refuses a surface over 10000 vertices; r_shadows 2 needs twice the vertices free in tess
for mi in range(len(meta['materials'])):
    parts = [[]]; pb = set(); pk = set()   # triangles in file order; a new part past 32 bones or MAXV vertices
    for t in np.flatnonzero(MAT == mi):
        tb = tri_bones(t); tk = tri_keys(t)
        if len(pb | tb) > 32 or len(pk | tk) > MAXV: parts.append([]); pb = set(); pk = set()
        parts[-1].append(t); pb |= tb; pk |= tk
    for pi, tri_ids in enumerate(parts):
        keymap = {}; verts = []; tris = []
        for t in tri_ids:
            idx3 = []
            for c in range(3):
                v = int(TV[t, c]); u = (round(float(UV[t, c, 0]), 6), round(float(1 - UV[t, c, 1]), 6))
                n = tuple(np.round(CN[t, c], 3)); k = (v, u, n); j = keymap.get(k)
                if j is None:
                    j = len(verts); keymap[k] = j; ws = weights(v)
                    verts.append(dict(co=tuple(POS[v]), n=tuple(CN[t, c]), uv=u, w=[w for _, w in ws], hb=[b for b, _ in ws]))
                idx3.append(j)
            tris.append((idx3[2], idx3[1], idx3[0]))
        brefs = sorted({b for v in verts for b in v['hb']})
        for v in verts: v['b'] = [brefs.index(b) for b in v['hb']]
        name = ('body' if mi == 0 else 'body_%s' % mkeys[mi]) + ('_p%d' % pi if pi else '')
        surfs.append(dict(name=name, flags=0, shader='%s/%s' % (MDIR, mkeys[mi]), parent=-1 if not surfs else 0,
                          verts=verts, tris=tris, brefs=brefs))
        skin[name] = mkeys[mi]
size = jka.write_glm(os.path.join(OUT, 'model.glm'), MDIR + '/model.glm', GLANAME,
                     len(names), surfs)
json.dump(dict(surfaces=skin, materials={k: meta['materials'][i] for i, k in enumerate(mkeys)}),
          open(os.path.join(OUT, 'skin.json'), 'w'), indent=1)
ext = POS[np.unique(TV)]
rep = dict(model=MODEL, entity=meta['entity'], bones=names, clips=clips, frames=len(F), pool=len(pool), unknown_groups=unknown, moved_groups=moved,
           extent_u=[ext.min(0).round(2).tolist(), ext.max(0).round(2).tolist()], glm_bytes=size,
           surfaces=[dict(name=s['name'], verts=len(s['verts']), tris=len(s['tris']), bones=len(s['brefs'])) for s in surfs],
           mdir=MDIR, gla=GLANAME + '.gla')
json.dump(rep, open(os.path.join(OUT, 'build_report.json'), 'w'), indent=1)
print('%s: %d verts, %d frames %s, extent %s..%s u' % (MODEL, sum(len(s['verts']) for s in surfs), len(F),
      [(c['name'], c['frames']) for c in clips], rep['extent_u'][0], rep['extent_u'][1]))
