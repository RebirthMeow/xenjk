"""Skeleton checks for an own GLA (any convert): twist, shrug, nod, hip pop.

python tools/w3chars/twist_check.py <model.gla> [<model.gla> ...] [--stock <_humanoid.gla>] [--cfg <animation.cfg>]
    [--json out.json]

- twist: angle between the hip line (femurYZ l-r) and the shoulder line (humerus l-r) seen from above, in the rest pose
  and in BOTH_STAND1. Stock Kyle: rest ~0, BOTH_STAND1 ~7 deg. A model prepped at the wrong facing shows ~85.
- shrug: shoulder joints above (+) / below (-) the cervical joint in BOTH_STAND1, units.
- nod: cranium tilt from the thoracic axis in BOTH_STAND1, degrees (identical for every GLA from make_gla_np: rotations are stock).
- hip pop: the largest pelvis rise between keys in BOTH_RUN1 (stock 0.79 u; installed own GLAs 0.67-0.93).
Exit 1 when a GLA's BOTH_STAND1 twist differs from stock by more than 10 deg.
"""
import sys, os, json
from pathlib import Path
import numpy as np
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[0] / 'cloth' / 'pipeline' / 'skeleton'))
import jkagla
from retarget_lib import pool_rigid, rigid_base, skin_mats

args = sys.argv[1:]
def opt(n, d=None):
    if n in args:
        i = args.index(n); v = args[i + 1]; del args[i:i + 2]; return v
    return d
def main_checkout():
    p = HERE.parents[1]
    if p.parent.name == 'worktrees' and p.parent.parent.name == '.claude': return p.parents[2]
    return p
STOCKDIR = main_checkout() / '.codex-research' / 'eve2b-glm-20261012' / 'src' / 'stock' / 'models' / 'players' / '_humanoid'
stock = opt('--stock', str(STOCKDIR / '_humanoid.gla'))
cfg = opt('--cfg', str(STOCKDIR / 'animation.cfg'))
jout = opt('--json')
anims = {}
for line in open(cfg, encoding='latin-1'):
    p = line.split()
    if len(p) >= 3 and p[0].startswith('BOTH_') and p[1].lstrip('-').isdigit(): anims[p[0]] = (int(p[1]), int(p[2]))

def frames(g, fr):
    names = [b['name'] for b in g['bones']]; par = [b['parent'] for b in g['bones']]
    A = pool_rigid(g['pool'])[g['idx'][fr]]
    F = skin_mats(A, par)
    Bh = np.array([rigid_base(b)[0] for b in g['bones']])
    G = F @ Bh[None]
    return {n: G[:, i] for i, n in enumerate(names)}, {n: Bh[i] for i, n in enumerate(names)}

def yaw_between(a, b):
    a = a[..., :2]; b = b[..., :2]
    ang = np.degrees(np.arctan2(a[..., 0] * b[..., 1] - a[..., 1] * b[..., 0], (a * b).sum(-1)))
    return np.abs(ang)

def measure(path):
    g = jkagla.read(path)
    s0, n1 = anims['BOTH_STAND1']; r0, rn = anims['BOTH_RUN1']
    G, B = frames(g, np.r_[s0:s0 + n1, r0:r0 + rn])
    P = {k: v[:, :3, 3] for k, v in G.items()}; Pb = {k: v[:3, 3] for k, v in B.items()}
    hip = P['lfemurYZ'] - P['rfemurYZ']; sh = P['lhumerus'] - P['rhumerus']
    twist_stand = float(yaw_between(hip[:n1], sh[:n1]).mean())
    twist_rest = float(yaw_between(Pb['lfemurYZ'] - Pb['rfemurYZ'], Pb['lhumerus'] - Pb['rhumerus']))
    shrug = float((((P['lhumerus'] + P['rhumerus']) / 2)[:n1, 2] - P['cervical'][:n1, 2]).mean())
    def fwd(Gm): return Gm[:, :3, :3]
    # nod: angle between the cranium->top direction and the thoracic up direction, both from rest axes
    up_c = np.einsum('fij,j->fi', fwd(G['cranium'][:n1]), np.linalg.inv(B['cranium'][:3, :3]) @ np.array([0, 0, 1.0]))
    up_t = np.einsum('fij,j->fi', fwd(G['thoracic'][:n1]), np.linalg.inv(B['thoracic'][:3, :3]) @ np.array([0, 0, 1.0]))
    nod = float(np.degrees(np.arccos(np.clip((up_c * up_t).sum(1), -1, 1))).mean())
    pel = P['pelvis'][n1:, 2]
    pop = float(np.abs(np.diff(pel)).max())
    return dict(gla=path, twist_rest=round(twist_rest, 2), twist_stand1=round(twist_stand, 2), shrug_u=round(shrug, 2),
                nod_deg=round(nod, 2), hip_pop_run1=round(pop, 2), frames=g['numFrames'])

ref = measure(stock); ref['gla'] = 'stock _humanoid'
rows = [ref] + [measure(p) for p in args]
for r in rows: print(json.dumps(r))
if jout: json.dump(rows, open(jout, 'w'), indent=1)
bad = [r for r in rows[1:] if abs(r['twist_stand1'] - ref['twist_stand1']) > 10]
sys.exit(1 if bad else 0)
