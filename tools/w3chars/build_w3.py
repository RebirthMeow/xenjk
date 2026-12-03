"""Witcher 3 export (w3_export.py) -> JKA GLM on the character's own proportions + joints for make_gla_np.py.

python tools/w3chars/build_w3.py <export dir> <model> <out dir> [--stock DIR] [--clavicle-fit 0|1 (default 0: W3 recipe)]
    [--maxv 9000]

<export dir> holds mesh.npz / mesh.json / tex from w3_export.py. <stock DIR> holds the stock models/players/_humanoid,
kyle (default: <repo main checkout>/.codex-research/eve2b-glm-20261012/src/stock/models/players, written by
tools/cloth/pipeline/model/extract.py).

Writes <out>/model.glm (GLA name models/players/_humanoid/<model>), joints.json (make_gla_np.py input), skin.json
(surface -> material key), bone_mapping.json, rest_fit.npz (each W3 bone's rest-fit transform, for w3_clips.py),
build_report.json.

Method (the repo's skeleton/build_np.py, generalised to the W3 man/woman rigs):
- W3 world metres, Z up, facing +Y -> turned 180 deg about Z (faces -Y, X = the model's left), x 37.5 u/m (source scale),
  then lifted so the soles rest on the stock +3.12 u.
- Bones merge by name (w3_export already took each bone's bind matrix from the main skeleton, face rig, dangles, parts).
  Core W3 bones map onto the 53 _humanoid bones; roll bones onto the humerus / radius / femur twist bones; every other
  bone (face rig, dangles, item bones) merges into its nearest mapped ancestor.
- Rest fit is rotation only, chained by forward kinematics: each mapped bone turns to point along the stock bone; joints
  keep the character's own segment lengths. Neck and head keep their source orientation; clavicles too with
  --clavicle-fit 0 (raised source shoulders otherwise shrug in every animation).
"""
import sys, os, json, math, re, collections
from pathlib import Path
import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[0] / 'cloth' / 'pipeline' / 'model'))
import jka

argv = sys.argv[1:]
def opt(name, default=None):
    return argv[argv.index(name) + 1] if name in argv else default
EXP, MODEL, OUT = argv[0], argv[1], argv[2]
def main_checkout():
    p = HERE.parents[1]
    if p.parent.name == 'worktrees' and p.parent.parent.name == '.claude': return p.parents[2]
    return p
STOCK = opt('--stock', str(main_checkout() / '.codex-research' / 'eve2b-glm-20261012' / 'src' / 'stock' / 'models' / 'players'))
CLAV_FIT = int(opt('--clavicle-fit', 0))
MAXV = int(opt('--maxv', 9000)); MAXT = 2 * MAXV
os.makedirs(OUT, exist_ok=True)
S = 37.5; Z0 = 3.12

gla = jka.read_gla(os.path.join(STOCK, '_humanoid', '_humanoid.gla'))
HB = {b['name']: b for b in gla['bones']}
HP = {n: b['base'][:, 3].copy() for n, b in HB.items()}
H2I = {b['name']: b['index'] for b in gla['bones']}
kyle = jka.read_glm(os.path.join(STOCK, 'kyle', 'model.glm'))

z = np.load(os.path.join(EXP, 'mesh.npz')); meta = json.load(open(os.path.join(EXP, 'mesh.json')))
TURN = np.diag([-1.0, -1.0, 1.0])     # 180 deg about Z: W3 faces +Y, the GLM faces -Y
def to_jka(p): return (np.asarray(p) @ TURN.T) * S

# ------------------------------------------------------------------ skeleton
EB = [dict(name=n, **b) for n, b in meta['bones'].items()]
EIDX = {b['name']: i for i, b in enumerate(EB)}
# topological order (parents first)
order = []; state = {}
def visit(i):
    if state.get(i) == 2: return
    state[i] = 1
    p = EB[i]['parent']
    if p in EIDX and state.get(EIDX[p]) != 1: visit(EIDX[p])
    state[i] = 2; order.append(i)
for i in range(len(EB)): visit(i)
EB = [EB[i] for i in order]; EIDX = {b['name']: i for i, b in enumerate(EB)}
EPAR = [EIDX.get(b['parent'], -1) for b in EB]
EHEAD = np.array([to_jka(np.array(b['matrix'])[:3, 3]) for b in EB])

core = {'pelvis': 'pelvis', 'torso': 'lower_lumbar', 'torso2': 'upper_lumbar', 'torso3': 'thoracic', 'neck': 'cervical',
        'head': 'cranium'}
for s in 'lr':
    core.update({f'{s}_shoulder': f'{s}clavical', f'{s}_bicep': f'{s}humerus', f'{s}_forearm': f'{s}radius',
                 f'{s}_hand': f'{s}hand', f'{s}_thigh': f'{s}femurYZ', f'{s}_shin': f'{s}tibia', f'{s}_foot': f'{s}talus',
                 f'{s}_toe': f'{s}talus',
                 f'{s}_thumb1': f'{s}_d1_j1', f'{s}_thumb2': f'{s}_d1_j2', f'{s}_thumb3': f'{s}_d1_j2',
                 f'{s}_index1': f'{s}_d2_j1', f'{s}_index2': f'{s}_d2_j2', f'{s}_index3': f'{s}_d2_j2'})
    for f in ('middle', 'ring', 'pinky'):
        core[f'{s}_{f}1'] = f'{s}_d4_j1'; core[f'{s}_{f}2'] = f'{s}_d4_j2'; core[f'{s}_{f}3'] = f'{s}_d4_j2'
    core[f'{s}_pinky0'] = f'{s}hand'
override = {}
for s in 'lr':
    override[f'{s}_bicep2'] = [(f'{s}humerusX', 1.0)]
    override[f'{s}_shoulderRoll'] = [(f'{s}humerus', 1.0)]
    for n in (f'{s}_forearmRoll1', f'{s}_forearmRoll2', f'{s}_handRoll'): override[n] = [(f'{s}radiusX', 1.0)]
    override[f'{s}_elbowRoll'] = [(f'{s}humerusX', 0.5), (f'{s}radius', 0.5)]
    for n in (f'{s}_legRoll', f'{s}_legRoll2'): override[n] = [(f'{s}femurX', 1.0)]
    override[f'{s}_kneeRoll'] = [(f'{s}femurX', 0.5), (f'{s}tibia', 0.5)]
    override[f'{s}_thumb_roll'] = [(f'{s}_d1_j1', 1.0)]
missing = [n for n in ('pelvis', 'torso', 'torso2', 'torso3', 'neck', 'head', 'l_bicep', 'r_hand', 'l_thigh', 'r_foot') if n not in EIDX]
if missing: raise SystemExit('not a W3 humanoid rig, missing ' + str(missing))
mapping = {}; rule = {}
for i, b in enumerate(EB):
    n = b['name']
    if n in override: mapping[n] = override[n]; rule[n] = 'override'; continue
    j = i
    while j >= 0 and EB[j]['name'] not in core and EB[j]['name'] not in override: j = EPAR[j]
    if j < 0: mapping[n] = [('pelvis', 1.0)]; rule[n] = 'default-pelvis'
    elif EB[j]['name'] in override: mapping[n] = override[EB[j]['name']]; rule[n] = 'under-override:' + EB[j]['name']
    else: mapping[n] = [(core[EB[j]['name']], 1.0)]; rule[n] = 'core' if j == i else 'ancestor:' + EB[j]['name']
json.dump([dict(w3=b['name'], humanoid=[dict(bone=a, fraction=f) for a, f in mapping[b['name']]], rule=rule[b['name']])
           for b in EB], open(os.path.join(OUT, 'bone_mapping.json'), 'w'), indent=1)

def rot_between(u, v):
    u = u / np.linalg.norm(u); v = v / np.linalg.norm(v); c = float(u @ v)
    if c > 1 - 1e-9: return np.eye(3)
    if c < -1 + 1e-9:
        a = np.cross(u, [1, 0, 0])
        if np.linalg.norm(a) < 1e-6: a = np.cross(u, [0, 1, 0])
        a /= np.linalg.norm(a); return 2 * np.outer(a, a) - np.eye(3)
    a = np.cross(u, v); s = np.linalg.norm(a); a /= s
    K = np.array([[0, -a[2], a[1]], [a[2], 0, -a[0]], [-a[1], a[0], 0]])
    return np.eye(3) + s * K + (1 - c) * (K @ K)
def E(n): return EHEAD[EIDX[n]]
def mean_of(names): return np.mean([E(n) for n in names if n in EIDX], axis=0)

def build_T(foot_dz):
    keyspec = {}
    def add(e, h, ec, hc, mode='dir'):
        if e in EIDX: keyspec[e] = (h, ec, hc, mode)
    add('pelvis', 'pelvis', E('torso'), HP['lower_lumbar'])
    add('torso', 'lower_lumbar', E('torso2'), HP['upper_lumbar'])
    add('torso2', 'upper_lumbar', E('torso3'), HP['thoracic'])
    add('torso3', 'thoracic', E('neck'), HP['cervical'])
    add('neck', 'cervical', None, None, 'ident')
    add('head', 'cranium', None, None, 'ident')
    for s in 'lr':
        if CLAV_FIT: add(f'{s}_shoulder', f'{s}clavical', E(f'{s}_bicep'), HP[f'{s}humerus'])
        else: add(f'{s}_shoulder', f'{s}clavical', None, None, 'inherit')
        add(f'{s}_bicep', f'{s}humerus', E(f'{s}_forearm'), HP[f'{s}radius'])
        add(f'{s}_forearm', f'{s}radius', E(f'{s}_hand'), HP[f'{s}hand'])
        add(f'{s}_hand', f'{s}hand', mean_of([f'{s}_index1', f'{s}_middle1', f'{s}_ring1', f'{s}_pinky1']),
            (HP[f'{s}_d2_j1'] + HP[f'{s}_d4_j1']) / 2)
        add(f'{s}_thigh', f'{s}femurYZ', E(f'{s}_shin'), HP[f'{s}tibia'])
        add(f'{s}_shin', f'{s}tibia', E(f'{s}_foot'), HP[f'{s}talus'])
        add(f'{s}_foot', f'{s}talus', None, None, 'ident')
    R = [None] * len(EB); T = [None] * len(EB)
    for i, b in enumerate(EB):
        n = b['name']; par = EPAR[i]
        Rp = R[par] if par >= 0 else np.eye(3); Tp = T[par] if par >= 0 else np.eye(4)
        jp = Tp[:3, :3] @ EHEAD[i] + Tp[:3, 3] if par >= 0 else EHEAD[i] + np.array([0, 0, foot_dz])
        if n in keyspec:
            h, ec, hc, mode = keyspec[n]
            if mode == 'dir': Rb = rot_between(Rp @ (ec - EHEAD[i]), hc - HP[h]) @ Rp
            elif mode == 'inherit': Rb = Rp
            else: Rb = np.eye(3)
            M = np.eye(4); M[:3, :3] = Rb; M[:3, 3] = jp - Rb @ EHEAD[i]
            R[i] = Rb; T[i] = M
        elif par < 0:
            R[i] = np.eye(3); T[i] = np.eye(4); T[i][2, 3] = foot_dz
        else:
            R[i] = Rp; T[i] = Tp.copy()
    return np.array(T)

# ------------------------------------------------------------------ mesh
POS = to_jka(z['pos']); TV = z['tv']; CN = z['cn'] @ TURN.T; UV = z['uv']; MAT = z['mat']
GN = meta['groups']
g2bone = np.array([EIDX.get(n, -1) for n in GN])
wr, wc, wv = z['wr'], z['wc'], z['wv'].astype(np.float64)
ok = g2bone[wc] >= 0
unknown_groups = sorted({GN[c] for c in wc[~ok]})
wr, wb, wv = wr[ok], g2bone[wc[ok]], wv[ok]
nvert = len(POS)
tot = np.bincount(wr, weights=wv, minlength=nvert); unweighted = tot == 0; tot[unweighted] = 1
wvn = wv / tot[wr]

def lbs(Tm):
    M = Tm[wb]
    p = np.einsum('kij,kj->ki', M[:, :3, :3], POS[wr]) + M[:, :3, 3]
    out = np.zeros((nvert, 3)); np.add.at(out, wr, p * wvn[:, None])
    Rv = np.zeros((nvert, 3, 3)); np.add.at(Rv, wr, M[:, :3, :3] * wvn[:, None, None])
    pel = Tm[EIDX['pelvis']]
    out[unweighted] = POS[unweighted] @ pel[:3, :3].T + pel[:3, 3]; Rv[unweighted] = pel[:3, :3]
    return out, Rv

# merged humanoid weights per vertex
acc = [collections.defaultdict(float) for _ in range(nvert)]
for r, b, w in zip(wr, wb, wvn):
    for hb, f in mapping[EB[b]['name']]: acc[r][hb] += float(w) * f
VW = []
for d in acc:
    if not d: VW.append([('pelvis', 1.0)]); continue
    items = sorted(d.items(), key=lambda x: -x[1])[:4]
    items = [(a, w) for a, w in items if w > 0.01] or items[:1]
    s = sum(w for _, w in items); VW.append([(a, w / s) for a, w in items])
DOM = [w[0][0] for w in VW]
used_v = np.zeros(nvert, bool); used_v[TV.ravel()] = True
feet = np.array([d in ('ltalus', 'rtalus') for d in DOM]) & used_v
if not feet.any(): raise SystemExit('no foot vertices')

T0 = build_T(0.0)
fit0, _ = lbs(T0)
FOOT_DZ = Z0 - fit0[feet, 2].min()
Tm = build_T(FOOT_DZ)
FIT, RV = lbs(Tm)
np.savez(os.path.join(OUT, 'rest_fit.npz'), names=np.array([b['name'] for b in EB]), T=Tm)   # w3_clips.py input
print('foot lift %.2f u, lowest foot %.2f' % (FOOT_DZ, FIT[feet, 2].min()))
# corner normals through each vertex's blended fit rotation
CNF = np.einsum('kij,kj->ki', RV[TV.ravel()], CN.reshape(-1, 3)).reshape(-1, 3, 3) if CN.ndim == 3 else None
CNF /= np.maximum(np.linalg.norm(CNF, axis=2, keepdims=True), 1e-12)

# ------------------------------------------------------------------ joints for the GLA
def J(n):
    i = EIDX[n]; return Tm[i][:3, :3] @ EHEAD[i] + Tm[i][:3, 3]
def Jm(names):
    pts = [J(n) for n in names if n in EIDX]; return np.mean(pts, axis=0)
HJ = {'model_root': np.zeros(3), 'pelvis': J('pelvis')}
for h, e in (('lower_lumbar', 'torso'), ('upper_lumbar', 'torso2'), ('thoracic', 'torso3'), ('cervical', 'neck'),
             ('cranium', 'head')):
    HJ[h] = J(e)
HJ['face'] = HJ['cranium'].copy()
for s in 'lr':
    HJ[f'{s}clavical'] = J(f'{s}_shoulder'); HJ[f'{s}humerus'] = J(f'{s}_bicep')
    HJ[f'{s}radius'] = J(f'{s}_forearm'); HJ[f'{s}hand'] = J(f'{s}_hand')
    HJ[f'{s}humerusX'] = (HJ[f'{s}humerus'] + HJ[f'{s}radius']) / 2
    HJ[f'{s}radiusX'] = (HJ[f'{s}radius'] + HJ[f'{s}hand']) / 2
    HJ[f'{s}femurYZ'] = J(f'{s}_thigh'); HJ[f'{s}tibia'] = J(f'{s}_shin'); HJ[f'{s}talus'] = J(f'{s}_foot')
    HJ[f'{s}femurX'] = (HJ[f'{s}femurYZ'] + HJ[f'{s}tibia']) / 2
    HJ[f'{s}_d1_j1'] = J(f'{s}_thumb1'); HJ[f'{s}_d1_j2'] = J(f'{s}_thumb2')
    HJ[f'{s}_d2_j1'] = J(f'{s}_index1'); HJ[f'{s}_d2_j2'] = J(f'{s}_index2')
    HJ[f'{s}_d4_j1'] = Jm([f'{s}_middle1', f'{s}_ring1', f'{s}_pinky1'])
    HJ[f'{s}_d4_j2'] = Jm([f'{s}_middle2', f'{s}_ring2', f'{s}_pinky2'])
def seglen(a, b, d): return float(np.linalg.norm(d[a] - d[b]))
RATIO = {}
for p in 'lr':
    RATIO[p + 'hand'] = float(np.linalg.norm((HJ[p + '_d2_j1'] + HJ[p + '_d4_j1']) / 2 - HJ[p + 'hand']) /
                              np.linalg.norm((HP[p + '_d2_j1'] + HP[p + '_d4_j1']) / 2 - HP[p + 'hand']))
    RATIO[p + 'thigh'] = seglen(p + 'femurYZ', p + 'tibia', HJ) / seglen(p + 'femurYZ', p + 'tibia', HP)
head_v = np.array([d == 'cranium' for d in DOM]) & used_v
hz = float(FIT[head_v, 2].max())
kz = max(v['co'][2] for s_, l in zip(kyle['surfaces'], kyle['lods'][0]) if s_['name'].startswith('head') and not s_['flags']
         for v in l['verts'])
RATIO['head'] = float((hz - HJ['cranium'][2]) / (kz - HP['cranium'][2]))
RATIO['root'] = float(HJ['pelvis'][2] / HP['pelvis'][2])
def derived(name, anchor, k): HJ[name] = HJ[anchor] + k * (HP[name] - HP[anchor])
for p in 'lr':
    derived(p + 'hang_tag_bone', p + 'hand', RATIO[p + 'hand'])
    derived(p + 'tail', p + 'femurYZ', RATIO[p + 'thigh'])
for n in ('ceyebrow', 'jaw', 'lblip2', 'leye', 'rblip2', 'ltlip2', 'rtlip2', 'reye'): derived(n, 'cranium', RATIO['head'])
derived('Motion', 'pelvis', RATIO['root'])
assert set(HJ) == set(HB), set(HB) ^ set(HJ)
assert HJ['lhand'][0] > 0 > HJ['rhand'][0], 'facing: the left hand must be at +X'
assert HJ['cranium'][2] > HJ['pelvis'][2] > HJ['ltalus'][2]
soles = {}
for p, sgn in (('l', 1), ('r', -1)):
    side = FIT[feet & (FIT[:, 0] * sgn > 0) & (FIT[:, 2] < HJ[p + 'talus'][2])]
    ymid = HJ[p + 'talus'][1]
    toe = side[side[:, 1] < ymid]; heel = side[side[:, 1] >= ymid]
    soles[p] = dict(toe=toe[toe[:, 2].argmin()].tolist(), heel=heel[heel[:, 2].argmin()].tolist())
json.dump(dict(joints={k: v.tolist() for k, v in HJ.items()}, stock={k: v.tolist() for k, v in HP.items()}, ratio=RATIO,
               soles=soles, head_top=hz, kyle_head_top=float(kz), clavicle_fit=CLAV_FIT),
          open(os.path.join(OUT, 'joints.json'), 'w'), indent=1)
print('head top %.1f u (kyle %.1f), ratios %s' % (hz, kz, {k: round(v, 3) for k, v in RATIO.items()}))

# ------------------------------------------------------------------ surfaces
region_of = {}
for n in HB:
    r = 'hips'
    if n in ('lower_lumbar', 'upper_lumbar', 'thoracic', 'cervical', 'lclavical', 'rclavical'): r = 'torso'
    elif n in ('cranium', 'face', 'jaw', 'ceyebrow', 'leye', 'reye') or 'lip' in n: r = 'head'
    elif n.startswith(('rhum', 'rrad', 'rhand', 'r_d', 'rhang')): r = 'r_arm'
    elif n.startswith(('lhum', 'lrad', 'lhand', 'l_d', 'lhang')): r = 'l_arm'
    elif n in ('rfemurYZ', 'rfemurX', 'rtibia', 'rtalus'): r = 'r_leg'
    elif n in ('lfemurYZ', 'lfemurX', 'ltibia', 'ltalus'): r = 'l_leg'
    region_of[n] = r
REGIONS = ['hips', 'torso', 'head', 'r_arm', 'l_arm', 'r_leg', 'l_leg']

# short material keys: part prefix + material slot, e.g. t1_10m0 ("t1_10_ma__novigrad_citizen" slot 0)
mkeys = []
for i, m in enumerate(meta['materials']):
    base = re.sub(r'_lod\d*$', '', m['object'])
    k = re.split(r'_(?:m[abg]|w[abg]|ch|m|w)__', base)[0]
    k = re.sub(r'[^a-z0-9_]', '', k.lower())[:14] + 'm%d' % m['slot']
    while k in mkeys: k += 'x'
    mkeys.append(k)

def make_surface(name, shader, parent_name, tri_ids):
    keymap = {}; verts = []; tris = []
    for t in tri_ids:
        idx = []
        for c in range(3):
            v = int(TV[t, c]); u = (round(float(UV[t, c, 0]), 6), round(float(1 - UV[t, c, 1]), 6))
            nn = tuple(np.round(CNF[t, c], 3))
            k = (v, u, nn); j = keymap.get(k)
            if j is None:
                j = len(verts); keymap[k] = j
                ws = VW[v]
                verts.append(dict(co=tuple(float(x) for x in FIT[v]), n=tuple(float(x) for x in CNF[t, c]), uv=u,
                                  w=[w for _, w in ws], hb=[b for b, _ in ws], src=v))
            idx.append(j)
        tris.append((idx[2], idx[1], idx[0]))   # the GLM stores the reverse of Blender's CCW order
    brefs = sorted({H2I[b] for v in verts for b in v['hb']})
    for v in verts: v['b'] = [brefs.index(H2I[b]) for b in v['hb']]
    return dict(name=name, flags=0, shader=shader, parent_name=parent_name, verts=verts, tris=tris, brefs=brefs)

def chunk_tris(tri_ids):
    chunks = []; cur = []; vs = set(); bs = set()
    for t in tri_ids:
        ks = {(int(TV[t, c]), round(float(UV[t, c, 0]), 6), round(float(UV[t, c, 1]), 6), tuple(np.round(CNF[t, c], 3)))
              for c in range(3)}
        nb = {H2I[b] for c in range(3) for b, _ in VW[int(TV[t, c])]}
        if cur and (len(vs | ks) > MAXV or len(cur) + 1 > MAXT or len(bs | nb) > 31):
            chunks.append(np.array(cur)); cur = []; vs = set(); bs = set()
        cur.append(int(t)); vs |= ks; bs |= nb
    if cur: chunks.append(np.array(cur))
    return chunks

treg = np.array([collections.Counter(region_of[DOM[v]] for v in TV[t]).most_common(1)[0][0] for t in range(len(TV))])
cen = FIT[TV].mean(axis=1)
groups = collections.OrderedDict()
for mi in range(len(meta['materials'])):
    for r in REGIONS:
        ids = np.flatnonzero((MAT == mi) & (treg == r))
        if len(ids) == 0: continue
        order = cen[ids, 2] * 10000 + np.arctan2(cen[ids, 1], cen[ids, 0])
        for k, ch in enumerate(chunk_tris(ids[np.argsort(order, kind='stable')])):
            groups.setdefault(r, []).append((mi, k, ch))
parent_of_region = {'hips': 'stupidtriangle_off', 'torso': 'hips', 'head': 'torso', 'r_arm': 'torso', 'l_arm': 'torso',
                    'r_leg': 'hips', 'l_leg': 'hips'}
SH = 'models/players/%s/' % MODEL
body = []; skin = {}
for r in REGIONS:
    lst = groups.get(r, [])
    if not lst: continue
    big = max(lst, key=lambda x: len(x[2]))
    for mi, k, ch in lst:
        nm = r if (mi, k) == big[:2] else f'{r}_{mkeys[mi]}' + (f'_{k}' if k else '')
        body.append(make_surface(nm, SH + mkeys[mi], r if nm != r else parent_of_region[r], ch))
        skin[nm] = mkeys[mi]
final = [dict(name='stupidtriangle_off', flags=2, shader='', parent_name=None,
              verts=[dict(co=(0, 0, 0), n=(0, 0, 1), uv=(0, 0), w=[1.0], b=[0]), dict(co=(1, 0, 0), n=(0, 0, 1), uv=(0, 0), w=[1.0], b=[0]),
                     dict(co=(0, 1, 0), n=(0, 0, 1), uv=(0, 0), w=[1.0], b=[0])], tris=[(0, 1, 2)], brefs=[H2I['pelvis']])]
for r in REGIONS:   # stock order: the region surfaces first, then their children
    final += [s for s in body if s['name'] == r]
missing_regions = [r for r in REGIONS if r not in [s['name'] for s in final]]
for r in missing_regions:   # stock code looks for these names; give each an empty-ish placeholder (off)
    final.append(dict(name=r, flags=2, shader='', parent_name=parent_of_region[r], verts=final[0]['verts'], tris=[(0, 1, 2)],
                      brefs=[H2I['pelvis']]))
final += [s for s in body if s['name'] not in REGIONS]
for i, ks in enumerate(kyle['surfaces']):   # tag surfaces (bolts) from kyle, moved onto this skeleton
    if not ks['flags'] & 1: continue
    ps = kyle['surfaces'][ks['parent']]['name'] if ks['parent'] >= 0 else 'torso'
    reg = 'torso'
    if ps.startswith('r_leg'): reg = 'r_leg'
    elif ps.startswith('l_leg'): reg = 'l_leg'
    elif ps.startswith('head'): reg = 'head'
    elif ps.startswith('r_'): reg = 'r_arm'
    elif ps.startswith('l_'): reg = 'l_arm'
    elif ps.startswith('hips'): reg = 'hips'
    kl = kyle['lods'][0][i]; verts = []
    for v in kl['verts']:
        co = np.zeros(3)
        for w_, bl in zip(v['w'], v['b']):
            hb = gla['bones'][kl['brefs'][bl]]['name']
            k = RATIO['rhand'] if hb == 'rhand' else RATIO['lhand'] if hb == 'lhand' else RATIO['head'] if hb == 'cranium' else 1.0
            co += w_ * (HJ[hb] + k * (np.array(v['co']) - HP[hb]))
        verts.append(dict(co=tuple(float(c) for c in co), n=v['n'], uv=v['uv'], w=v['w'], b=v['b']))
    final.append(dict(name=ks['name'], flags=1, shader='', parent_name=reg, verts=verts, tris=[tuple(t) for t in kl['tris']],
                      brefs=list(kl['brefs'])))
names = [s['name'] for s in final]
assert len(set(names)) == len(names), [n for n, c in collections.Counter(names).items() if c > 1]
for s in final:
    s['parent'] = names.index(s['parent_name']) if s['parent_name'] in names else -1
    assert s['parent'] < names.index(s['name']), (s['name'], s['parent_name'])
    assert len(s['verts']) <= 10000 and len(s['brefs']) <= 32 and len(s['name']) <= 63, s['name']
size = jka.write_glm(os.path.join(OUT, 'model.glm'), f'models/players/{MODEL}/model.glm', f'models/players/_humanoid/{MODEL}', 53, final)

rep = dict(model=MODEL, export=os.path.abspath(EXP), entity=meta['entity'], appearance=meta['appearance'], scale=S,
           foot_dz=float(FOOT_DZ), head_top=hz, bytes=size, clavicle_fit=CLAV_FIT, unknown_groups=unknown_groups,
           unweighted_vertices=int((unweighted & used_v).sum()),
           default_pelvis_bones=[n for n, r in rule.items() if r == 'default-pelvis'],
           surfaces=[dict(name=s['name'], flags=s['flags'], parent=s['parent'], verts=len(s['verts']), tris=len(s['tris']),
                          bone_refs=len(s['brefs']), shader=s['shader']) for s in final])
rep['totals'] = dict(surfaces=len(final), verts=sum(len(s['verts']) for s in final if not s['flags']),
                     tris=sum(len(s['tris']) for s in final if not s['flags']))
json.dump(rep, open(os.path.join(OUT, 'build_report.json'), 'w'), indent=1)
json.dump(dict(surfaces=skin, materials={k: meta['materials'][i] for i, k in enumerate(mkeys)}),
          open(os.path.join(OUT, 'skin.json'), 'w'), indent=1)
print('%s: %d surfaces, %d verts, %d tris, %d bytes; unknown groups %d, unweighted %d' % (
    MODEL, len(final), rep['totals']['verts'], rep['totals']['tris'], size, len(unknown_groups), rep['unweighted_vertices']))
