"""Copy frame ranges of one own GLA onto another own GLA (both on Kyle's 53 bones), and the relaxed-rest fix.

python tools/w3chars/gla_retarget.py --dst cameo.gla --out new.gla [--src townsfolk.gla --ranges 21376:21500,...]
    [--relax CLAV_DEG NOD_DEG] [--relax-all] [--json report.json]

- Retarget (make_gla_np's method with a W3 townsfolk GLA as the source instead of _humanoid.gla): every bone keeps the
  source's GLOBAL rotation per frame (identical local rotations); positions are rebuilt from the destination's own
  rest offsets (offset scaled by k = |own offset| / |source offset| along each anchor); model_root/pelvis/Motion are
  scaled about the source's rest ankle height by the leg ratio, then each frame is moved vertically so the lower ankle
  rises above its own rest height as much as the source's does (feet stay on the ground; Gaussian-smoothed, sigma 2
  frames, within each range). The new frames go after the destination's last frame; the report gives the mapping.
  First each source radius is turned to point at its hand (aim_forearms: the townsfolk GLAs drive radius by W3's
  r_elbowRoll, which takes only part of the elbow bend).
- Relax (the Install 64 fix for converts from raised-shoulder T-pose rigs, rewritten from the memory note; the old
  gla_relax.py lane is gone): each clavicle turns CLAV_DEG down about its pivot, the humerus and everything below it
  move with the clavicle tip but keep their animated orientation (grips and swings unchanged); the cranium and the
  face bones turn NOD_DEG chin-up about the cranium pivot. --relax applies it to the appended frames; with --relax-all
  to every frame of the destination too (a GLA that never had it). A GLA that has it already (Faye) gets --relax on the
  appended frames only.
"""
import argparse
import json
import os
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'cloth' / 'pipeline' / 'skeleton'))
import jkagla                                                             # noqa: E402
from retarget_lib import pool_rigid, rigid_base, skin_mats, topo         # noqa: E402


def decode(g, frames):
    A = pool_rigid(g['pool'])[g['idx'][frames]]
    par = [b['parent'] for b in g['bones']]
    Bh = np.array([rigid_base(b)[0] for b in g['bones']])
    return skin_mats(A, par) @ Bh[None], Bh


def descendants(par, root):
    out = {root}
    changed = True
    while changed:
        changed = False
        for i, p in enumerate(par):
            if p in out and i not in out:
                out.add(i)
                changed = True
    return sorted(out)


def rodrigues(axis, ang):
    """(n,3) unit axes, scalar angle (rad) -> (n,3,3)"""
    K = np.zeros((len(axis), 3, 3))
    K[:, 0, 1], K[:, 0, 2], K[:, 1, 2] = -axis[:, 2], axis[:, 1], -axis[:, 0]
    K[:, 1, 0], K[:, 2, 0], K[:, 2, 1] = axis[:, 2], -axis[:, 1], axis[:, 0]
    return np.eye(3)[None] + np.sin(ang) * K + (1 - np.cos(ang)) * (K @ K)


def relax(G, names, par, clav_deg, nod_deg):
    """in place on global bone frames G (nfr,nb,4,4)"""
    NI = {n: i for i, n in enumerate(names)}
    up = np.array([0.0, 0.0, 1.0])
    for s in 'lr':
        c, h = NI[s + 'clavical'], NI[s + 'humerus']
        piv = G[:, c, :3, 3].copy()
        d = G[:, h, :3, 3] - piv
        ax = np.cross(d, up)
        ax /= np.maximum(np.linalg.norm(ax, axis=1, keepdims=True), 1e-9)
        Q = rodrigues(ax, -np.radians(clav_deg))      # about d x up, negative: the tip goes down
        G[:, c, :3, :3] = Q @ G[:, c, :3, :3]
        shift = np.einsum('fij,fj->fi', Q, d) - d
        for i in descendants(par, h):
            G[:, i, :3, 3] += shift
    cr = NI['cranium']
    piv = G[:, cr, :3, 3].copy()
    lat = G[:, NI['lhumerus'], :3, 3] - G[:, NI['rhumerus'], :3, 3]
    lat -= (lat @ up)[:, None] * up
    lat /= np.maximum(np.linalg.norm(lat, axis=1, keepdims=True), 1e-9)
    Q = rodrigues(lat, -np.radians(nod_deg))  # chin-up: -angle about l-r (matches Faye's Install 64 GLA vs a stock-rotation one)
    for i in descendants(par, cr):
        G[:, i, :3, :3] = Q @ G[:, i, :3, :3]
        G[:, i, :3, 3] = piv + np.einsum('fij,fj->fi', Q, G[:, i, :3, 3] - piv)


TWIST = (('lhumerusX', 'lhumerus', 'lradius'), ('rhumerusX', 'rhumerus', 'rradius'),
         ('lradiusX', 'lradius', 'lhand'), ('rradiusX', 'rradius', 'rhand'))


def twist_about(G, NI, t, p, c):
    """(angle deg, unit axis in p's frame): twist bone t's rotation relative to its parent p about the p->c direction"""
    rel = np.einsum('fji,fjk->fik', G[:, NI[p], :3, :3], G[:, NI[t], :3, :3])
    ax = np.einsum('fji,fj->fi', G[:, NI[p], :3, :3], G[:, NI[c], :3, 3] - G[:, NI[p], :3, 3])
    ax /= np.linalg.norm(ax, axis=1, keepdims=True)
    w = np.sqrt(np.clip(1 + np.trace(rel, axis1=1, axis2=2), 1e-12, None)) / 2
    v = np.stack([rel[:, 2, 1] - rel[:, 1, 2], rel[:, 0, 2] - rel[:, 2, 0], rel[:, 1, 0] - rel[:, 0, 1]], 1) / (4 * w[:, None])
    return np.degrees(2 * np.arctan2((v * ax).sum(1), w)), ax


def aim_forearms(G, B, NI):
    """in place on global bone frames G (nfr,nb,4,4), rest frames B: turn each radius by the shortest arc that points
    its rest radius->hand offset at its hand. The W3 townsfolk GLAs drive radius by r_elbowRoll, a helper that takes
    only part of the elbow bend (their mesh hangs elbow skin on it); a Kyle-weighted mesh hangs the whole forearm on
    radius, so its forearm stopped short of the bend and the wrist skin stretched to the hand (Faye's raised goblet:
    7 u on a 7.3 u forearm). Hand, twist bone and fingers keep their global frames."""
    for s in 'lr':
        r, h = NI[s + 'radius'], NI[s + 'hand']
        o = (np.linalg.inv(B[r]) @ B[h][:, 3])[:3]
        u = np.einsum('fij,j->fi', G[:, r, :3, :3], o / np.linalg.norm(o))
        v = G[:, h, :3, 3] - G[:, r, :3, 3]
        v /= np.linalg.norm(v, axis=1, keepdims=True)
        ax = np.cross(u, v)
        sn = np.linalg.norm(ax, axis=1)
        ang = np.arctan2(sn, (u * v).sum(1))
        ax /= np.maximum(sn, 1e-12)[:, None]
        K = np.zeros((len(G), 3, 3))
        K[:, 0, 1], K[:, 0, 2], K[:, 1, 2] = -ax[:, 2], ax[:, 1], -ax[:, 0]
        K[:, 1, 0], K[:, 2, 0], K[:, 2, 1] = ax[:, 2], -ax[:, 1], ax[:, 0]
        Q = np.eye(3)[None] + np.sin(ang)[:, None, None] * K + (1 - np.cos(ang))[:, None, None] * (K @ K)
        G[:, r, :3, :3] = Q @ G[:, r, :3, :3]


def twist_bias(gs, first=21376, step=5):
    """the source's constant twist-bone offset over its own clips (frames from <first>): the W3 townsfolk rig carries
    its arm-roll bones at about +-28 deg in every W3 frame (its own mesh is built for it); a mesh weighted for Kyle's
    animations (twist ~0 on average) wrings its upper arm with it"""
    NI = {b['name']: i for i, b in enumerate(gs['bones'])}
    G, B = decode(gs, np.arange(first, gs['numFrames'], step))
    aim_forearms(G, B, NI)
    return {t: float(np.median(twist_about(G, NI, t, p, c)[0])) for t, p, c in TWIST}


def retarget(gs, gd, frames, ranges, untwist=None):
    names = [b['name'] for b in gs['bones']]
    assert names == [b['name'] for b in gd['bones']], 'bone lists differ'
    NI = {n: i for i, n in enumerate(names)}
    par = [b['parent'] for b in gs['bones']]
    G, Bs = decode(gs, frames)
    aim_forearms(G, Bs, NI)
    Bd =np.array([rigid_base(b)[0] for b in gd['bones']])
    rot_diff = max(float(np.degrees(np.arccos(np.clip((np.trace(Bs[i, :3, :3].T @ Bd[i, :3, :3]) - 1) / 2, -1, 1))))
                   for i in range(len(names)))
    P, Pn = Bs[:, :3, 3], Bd[:, :3, 3]
    ankle = lambda X: min(X[NI['ltalus'], 2], X[NI['rtalus'], 2])
    ZG = ankle(P)
    leg = lambda X: X[NI['pelvis'], 2] - ankle(X)
    r = leg(Pn) / leg(P)
    anchor = list(par)
    for s in 'lr':
        anchor[NI[s + 'humerus']] = NI[s + 'clavical']
        for dd in ('d1', 'd2', 'd4'):
            anchor[NI['%s_%s_j1' % (s, dd)]] = NI[s + 'hand']
            anchor[NI['%s_%s_j2' % (s, dd)]] = NI['%s_%s_j1' % (s, dd)]
        anchor[NI[s + 'hang_tag_bone']] = NI[s + 'hand']
    roots = [NI['model_root'], NI['pelvis'], NI['Motion']]
    G2 = G.copy()
    # the source's constant arm-roll offset off the twist bones (rotation in place about the parent->child line)
    for t, p, c in TWIST if untwist else ():
        b = untwist.get(t, 0.0)
        if abs(b) < 2.0:
            continue
        _, ax = twist_about(G, NI, t, p, c)
        Q = rodrigues(ax, -np.radians(b))          # in the parent's frame
        rel = np.einsum('fji,fjk->fik', G[:, NI[p], :3, :3], G[:, NI[t], :3, :3])
        G2[:, NI[t], :3, :3] = G[:, NI[p], :3, :3] @ Q @ rel
    for i in roots:
        t = G[:, i, :3, 3]
        G2[:, i, :3, 3] = np.stack([r * t[:, 0], r * t[:, 1], ZG + r * (t[:, 2] - ZG)], -1)
    order, seen = [], set(roots)

    def visit(i):
        if i in seen:
            return
        visit(anchor[i])
        seen.add(i)
        order.append(i)
    for i in range(len(names)):
        visit(i)
    for i in order:
        a = anchor[i]
        o = (np.linalg.inv(Bs[a]) @ np.append(P[i], 1))[:3]
        o2 = (np.linalg.inv(Bd[a]) @ np.append(Pn[i], 1))[:3]
        k = float(np.clip(np.linalg.norm(o2) / np.linalg.norm(o), 0.5, 2.0)) if np.linalg.norm(o) > 0.5 else 1.0
        Gi = np.linalg.inv(G[:, a])
        t = np.einsum('fij,fj->fi', Gi[:, :3, :3], G[:, i, :3, 3]) + Gi[:, :3, 3]
        G2[:, i, :3, 3] = np.einsum('fij,fj->fi', G2[:, a, :3, :3], o2 + k * (t - o)) + G2[:, a, :3, 3]
    # feet: the lower ankle's rise over its rest height, as in the source
    zs = np.minimum(G[:, NI['ltalus'], 2, 3], G[:, NI['rtalus'], 2, 3]) - ankle(P)
    zd = np.minimum(G2[:, NI['ltalus'], 2, 3], G2[:, NI['rtalus'], 2, 3]) - ankle(Pn)
    dz = zs - zd
    o = np.arange(-6, 7)
    w = np.exp(-0.5 * (o / 2.0) ** 2)
    w /= w.sum()
    pos = 0
    for a_, b_ in ranges:
        n = b_ - a_
        x = dz[pos:pos + n]
        dz[pos:pos + n] = sum(wi * x[np.clip(np.arange(n) + oi, 0, n - 1)] for oi, wi in zip(o, w))
        pos += n
    G2[:, :, 2, 3] += dz[:, None]
    return G2, Bd, dict(leg_ratio=round(float(r), 4), rest_rotation_diff_deg=round(rot_diff, 3),
                        untwist={k: round(v, 1) for k, v in (untwist or {}).items()},
                        dz_min=round(float(dz.min()), 3), dz_max=round(float(dz.max()), 3))


def finger_map(G, Bd, names, pairs):
    """drive one finger chain by another (in place on G): 'l_d1:l_d2' turns l_d1_j1/j2 like l_d2_j1/j2 relative to the
    hand, each joint kept at its own offset. For a convert whose fingers were skinned to the thumb chain (Dante: 741
    finger vertices on l_d1_j2, 54 on d2): W3 grips move the thumb apart from the fingers."""
    NI = {n: i for i, n in enumerate(names)}
    for pair in pairs:
        a, b = pair.split(':')
        s = a[0]
        hand = NI[s + 'hand']
        prev_a, prev_b = hand, hand
        for j in ('_j1', '_j2'):
            ia, ib = NI[a + j], NI[b + j]
            rel = np.einsum('fji,fjk->fik', G[:, prev_b, :3, :3], G[:, ib, :3, :3])
            off = (np.linalg.inv(Bd[prev_a]) @ np.append(Bd[ia][:3, 3], 1))[:3]
            G[:, ia, :3, :3] = G[:, prev_a, :3, :3] @ rel
            G[:, ia, :3, 3] = np.einsum('fij,j->fi', G[:, prev_a, :3, :3], off) + G[:, prev_a, :3, 3]
            prev_a, prev_b = ia, ib


def to_pool(G, Bd, par):
    F = G @ np.linalg.inv(Bd)[None]
    Fi = np.linalg.inv(F)
    A = np.empty_like(F)
    for i in range(len(par)):
        A[:, i] = F[:, i] if par[i] < 0 else Fi[:, par[i]] @ F[:, i]
    return jkagla.encode(A[:, :, :3, :].reshape(-1, 3, 4)).reshape(len(G), len(par), 7)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dst', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--src')
    ap.add_argument('--ranges', default='', help='first:end(exclusive),... in the source GLA')
    ap.add_argument('--relax', nargs=2, type=float, metavar=('CLAV_DEG', 'NOD_DEG'))
    ap.add_argument('--relax-all', action='store_true')
    ap.add_argument('--finger-map', default='', help='a:b,... drive finger chain a like chain b (appended frames)')
    ap.add_argument('--keep-twist', action='store_true', help='keep the source arm-roll offset')
    ap.add_argument('--json')
    a = ap.parse_args()
    gd = jkagla.read(a.dst)
    names = [b['name'] for b in gd['bones']]
    par = [b['parent'] for b in gd['bones']]
    nb, nfr = len(names), gd['numFrames']
    rep = dict(dst=a.dst, dst_frames=nfr)
    old_enc = gd['pool'][gd['idx']]                     # (nfr, nb, 7)
    if a.relax_all:
        assert a.relax, '--relax-all needs --relax'
        chunks = []
        for s in range(0, nfr, 2000):
            fr = np.arange(s, min(nfr, s + 2000))
            G, Bd = decode(gd, fr)
            relax(G, names, par, *a.relax)
            chunks.append(to_pool(G, Bd, par))
        old_enc = np.concatenate(chunks)
        rep['relaxed_all'] = a.relax
    new_enc = np.zeros((0, nb, 7), np.uint16)
    mapping = []
    if a.src:
        gs = jkagla.read(a.src)
        ranges = [tuple(int(v) for v in x.split(':')) for x in a.ranges.split(',') if x]
        frames = np.concatenate([np.arange(f, e) for f, e in ranges])
        G2, Bd, info = retarget(gs, gd, frames, ranges, None if a.keep_twist else twist_bias(gs))
        if a.relax:
            relax(G2, names, par, *a.relax)
        if a.finger_map:
            finger_map(G2, Bd, names, a.finger_map.split(','))
            info['finger_map'] = a.finger_map
        new_enc = to_pool(G2, Bd, par)
        pos = nfr
        for f, e in ranges:
            mapping.append((f, e, pos, pos + e - f))
            pos += e - f
        rep.update(src=a.src, retarget=info, mapping=mapping)
    enc = np.concatenate([old_enc, new_enc]).reshape(-1, 7)
    pool, inv = np.unique(enc, axis=0, return_inverse=True)
    idx = inv.reshape(-1, nb)
    bones = [dict(name=b['name'], flags=b['flags'], parent=b['parent'], base=b['base'], baseinv=b['baseinv'],
                  children=b['children']) for b in gd['bones']]
    rep['bytes'] = jkagla.write(a.out, gd['name'], gd['scale'], bones, idx, pool)
    rep.update(out=a.out, frames=int(len(idx)), pool=int(len(pool)))
    if a.json:
        json.dump(rep, open(a.json, 'w'), indent=1)
    print(json.dumps({k: v for k, v in rep.items() if k != 'mapping'}, indent=1), 'ranges', len(mapping))


if __name__ == '__main__':
    main()
