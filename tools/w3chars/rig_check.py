"""Checks for a build_rig.py convert (critters, town animals), read back from the written GLM and GLA.

python -I tools/w3chars/rig_check.py <export dir> <build dir> <model> [--json out.json] [--max-err 1.0]

Per clip of the build's clips.frames, every few frames:
- error: each GLM vertex skinned by the decoded GLA (the engine's pool decode, its 4 weights) against W3's own
  skinning of the same vertex (every W3 weight, the clip as exported, the build's ground shift), game units. A bone
  turned the wrong way (a twisted leg, a wrong facing) shows up here as tens of units;
- facing: the head is toward -Y from the pelvis (the GLM faces -Y like the players);
- twist: the angle, seen from above, between the hind legs' line (l/r thigh) and the front legs' line (l/r
  shoulder or upper arm). W3 rigs face +Y; a convert turned the wrong way about one axis shows the legs crossed;
- ground: the lowest vertex (feet on the ground at Z 0) and the height (highest vertex), units;
- seam: for a loop, the largest vertex jump from its last frame back to its first, against the largest jump
  between two neighbouring frames inside the clip.
Exits 1 when a clip's 99th percentile error passes --max-err or the facing is wrong.
"""
import sys, os, json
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
JSON = opt('--json'); MAXERR = float(opt('--max-err', 1.0))
EXP, BUILD, MODEL = args[:3]
S = 37.5; TURN = np.diag([-1.0, -1.0, 1.0])
def conv(M):
    M = np.asarray(M, float); out = np.tile(np.eye(4), M.shape[:-2] + (1, 1))
    out[..., :3, :3] = TURN @ M[..., :3, :3] @ TURN.T; out[..., :3, 3] = (M[..., :3, 3] @ TURN.T) * S
    return out

rep = json.load(open(os.path.join(BUILD, 'build_report.json')))
z = np.load(os.path.join(EXP, 'mesh.npz')); meta = json.load(open(os.path.join(EXP, 'mesh.json')))
an = json.load(open(os.path.join(EXP, 'anims.json'))); AN = np.load(os.path.join(EXP, 'anims.npz'))
names = an['bones']; NI = {n: i for i, n in enumerate(names)}
g = jkagla.read(os.path.join(BUILD, MODEL + '.gla')); D = jkagla.decode_pool(g['pool'])
par = [b['parent'] for b in g['bones']]; assert [b['name'] for b in g['bones']] == names
m = jka.read_glm(os.path.join(BUILD, 'model.glm'))
# GLM vertices (all surfaces of LOD 0)
gp, gw, gb = [], [], []
for s in m['lods'][0]:
    for v in s['verts']:
        gp.append(v['co']); gw.append(v['w'] + [0] * (4 - len(v['w']))); gb.append([s['brefs'][b] for b in v['b']] + [0] * (4 - len(v['b'])))
gp, gw, gb = np.array(gp), np.array(gw), np.array(gb)
# W3 reference: every GLM vertex comes from one W3 vertex; match by rest position
POS = (z['pos'] @ TURN.T) * S
used = np.unique(z['tv'])
from scipy.spatial import cKDTree
d, near = cKDTree(POS[used]).query(gp); src = used[near]
assert d.max() < 1e-3, 'GLM vertex with no W3 vertex at its rest position (%.4f u)' % d.max()
def mover(n):
    while n and n not in NI: n = meta['bones'].get(n, {}).get('parent')
    return n
GN = meta['groups']; g2b = np.array([NI.get(mover(n), -1) for n in GN])
wr, wc, wv = z['wr'], z['wc'], z['wv'].astype(float)
ok = g2b[wc] >= 0; wr, wb, wv = wr[ok], g2b[wc[ok]], wv[ok]
wsum = np.zeros(len(POS)); np.add.at(wsum, wr, wv)
Bw = conv(np.array([meta['bones'][n]['matrix'] for n in names])); Binv = np.linalg.inv(Bw)
G0w = np.array([meta['bones'][n]['matrix'] for n in names])

def glm_frame(fr):
    A = np.tile(np.eye(4), (len(names), 1, 1)); A[:, :3] = D[g['idx'][fr]]
    F = A.copy()
    for i, p in enumerate(par):
        if p >= 0: F[i] = F[p] @ A[i]
    P = np.zeros_like(gp)
    for k in range(4):
        P += gw[:, k:k + 1] * (np.einsum('nij,nj->ni', F[gb[:, k], :3, :3], gp) + F[gb[:, k], :3, 3])
    return P, F

def w3_frame(G):
    M = conv(G) @ Binv
    p = np.einsum('kij,kj->ki', M[wb][:, :3, :3], POS[wr]) + M[wb][:, :3, 3]
    out = np.zeros((len(POS), 3)); np.add.at(out, wr, p * wv[:, None])
    out /= np.maximum(wsum, 1e-9)[:, None]
    return out[src]

def pick(*cands):
    for c in cands:
        if c in NI: return NI[c]
    return None
hl, hr_ = pick('l_thigh', 'l_thight'), pick('r_thigh', 'r_thight')
fl, fr_ = pick('l_shoulder', 'l_arm', 'l_bicep'), pick('r_shoulder', 'r_arm', 'r_bicep')
head, pelvis = pick('head'), pick('pelvis', 'body')

def twist_of(J):
    a = J[hl, :2] - J[hr_, :2]; b = J[fl, :2] - J[fr_, :2]
    return float(np.degrees(np.arctan2(a[0] * b[1] - a[1] * b[0], a @ b)))
if None not in (hl, hr_, fl, fr_):
    J0 = Bw[:, :3, 3]
    print('rest: twist %.1f deg, head-pelvis y %.1f u, l thigh x %.1f, l front x %.1f (left is +X when facing -Y)' % (
        twist_of(J0), J0[head, 1] - J0[pelvis, 1], J0[hl, 0], J0[fl, 0]))
out = []; bad = []
for c in rep['clips']:
    G = np.array(AN[c['name']], float)
    if c.get('root_shift_m'): G[:, :, :2, 3] -= np.array(c['root_shift_m'])
    errs = []; zmin = 1e9; zmax = -1e9; twist = []; facing = []; prev = None; step = 0.0
    for k in range(c['frames']):
        P, F = glm_frame(c['first'] + k)
        zmin = min(zmin, P[:, 2].min()); zmax = max(zmax, P[:, 2].max())
        if prev is not None: step = max(step, float(np.linalg.norm(P - prev, axis=1).max()))
        prev = P
        if k == 0: first = P
        if k % max(1, c['frames'] // 10) == 0:
            errs.append(np.linalg.norm(P - w3_frame(G[k]), axis=1))
            J = (F @ Bw)[:, :3, 3]   # joint positions in this frame
            if None not in (hl, hr_, fl, fr_):
                twist.append(twist_of(J))
            if head is not None and pelvis is not None: facing.append(float(J[head, 1] - J[pelvis, 1]))
    e = np.concatenate(errs)
    r = dict(name=c['name'], frames=c['frames'], loops=c['loops'], err_p50=round(float(np.percentile(e, 50)), 3),
             err_p99=round(float(np.percentile(e, 99)), 3), err_max=round(float(e.max()), 2),
             zmin=round(float(zmin), 2), height=round(float(zmax), 2), max_step=round(step, 2),
             twist_deg=round(max(twist, key=abs), 1) if twist else None,
             head_minus_pelvis_y=round(min(facing), 1) if facing else None)
    if c['loops']: r['seam'] = round(float(np.linalg.norm(first - prev, axis=1).max()), 2)
    out.append(r)
    if r['err_p99'] > MAXERR or (facing and max(facing) > 0): bad.append(c['name'])
    print('%-26s %4d fr loop %d  err p99 %.3f max %.2f  z %.2f..%.2f  twist %s  head-pelvis y %s  step %.2f%s' % (
        c['name'], c['frames'], c['loops'], r['err_p99'], r['err_max'], r['zmin'], r['height'], r['twist_deg'],
        r['head_minus_pelvis_y'], r['max_step'], ('  seam %.2f' % r['seam']) if 'seam' in r else ''))
if JSON: json.dump(dict(model=MODEL, bones=len(names), verts=len(gp), tris=sum(len(s['tris']) for s in m['lods'][0]),
                        surfaces=len(m['surfaces']), clips=out), open(JSON, 'w'), indent=1)
print('%s: %d bones, %d verts, %d tris, %d surfaces' % (MODEL, len(names), len(gp), sum(len(s['tris']) for s in m['lods'][0]), len(m['surfaces'])))
if bad: print('FAIL: %s' % bad); sys.exit(1)
