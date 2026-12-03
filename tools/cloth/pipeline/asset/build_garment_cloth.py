r"""Build an SKA1 v2 cloth asset (docs/cloth/FORMAT.md) for a garment of a converted player model from its render mesh
alone, for models whose source has no cloth sim mesh or max-distance paint (most game rips).

    python -I build_garment_cloth.py --glm model.glm --gla model.gla --surface torso_cape --out model.cloth
    python -I build_garment_cloth.py --glm model.glm --gla model.gla --pin-band 4 --out model.cloth \
        --surface hips_skirt,torso_skirt,r_leg_skirt,l_leg_skirt

The garment may be split over several GLM surfaces (the converter cuts it at the hips/torso/leg regions); they are
welded by position into one sim sheet, and each surface keeps its own render wrap.

Layers. Garments usually come as layered geometry, not a single sheet:
- a closed slab: outer face and lining joined at the rim, normals facing apart;
- stacked panels: separate sheets a centimetre or more apart, normals facing the same way.
Both are found per UV chart. Two charts that are each other's nearest chart and less than --pair-gap cm apart (median
face gap, from the closer side) form a pair:
- each covers the other (95 % of faces within 2 x --pair-gap): the one lying further out from the body is simulated
  and the other is wrapped onto it (a slab's lining);
- one covers the other (within --cover-max): the larger is simulated and the smaller rides on it (a short over-panel);
- neither covers the other: both are simulated.
Unpaired charts (a collar band, a waistband) are simulated. Wrapped render vertices sit barycentrically on their
closest sim triangle plus an offset along its normal.

Separately simulated garments do not collide with each other, so one lying a centimetre or two over another (flaps
over a skirt) crosses it. --ride lists surfaces that are wrapped onto the others instead of simulated; that holds only
while the sheet under them bends little. --freeze-pieces pins whole sim pieces (indices in the report's "pieces",
largest first), which then keep their source skinning, so that only the outermost garment simulates.

Pins (a particle is pinned when any rule holds):
- --pin-band B: within B cm of the top of its own connected piece (the waist line of a hanging panel);
- --pin-z Z with --pin-dist D: at or above Z and within D cm of the body;
- --pin-charts-above Z: every sim chart that lies wholly above Z (a collar).
Every piece must get a pin. Pinned particles' leg weight moves onto --pin-leg-to (default pelvis; '' keeps the source
skinning). Use '' for a skirt that sits on the hips: on the pelvis its waist stays put while the hips move through it.
--free-leg-keep f keeps that fraction of the leg weight on free particles (the rest goes to --pin-leg-to). A long
panel skinned to the thigh is driven toward a pose that juts out with the thigh in a crouch; on the pelvis it hangs and
the leg capsules push it. A short skirt over the thighs wants the leg weight (1.0), or the thighs poke through.

Reach and drive: maxDist = min(geodesic distance to the pins x --reach-scale, --reach-max); animDrive map =
max(--drive-floor, --drive-max e^(-geo/--drive-falloff)), defaults 1, 10, 30. --param animDriveStiffness=... scales the
whole map (solver default 0.15). Short skirts: less reach and more drive; long panels that should swing: more reach.

Colliders: capsules between bone origins for thighs, shins, upper arms, forearms and clavicles. Radius = the
--cap-pct percentile (default 50) of the distances of the body vertices nearest that segment and skinned to that limb.
The torso is a set of tessellated capsule meshes (pelvis..cervical, radius fitted to the back side), rigid on the
lower bone. Body = every other surface except heads, hair, eyes, teeth, lashes and beards (--body overrides).

Writes <out>, <out>_report.json (charts and their roles, pieces, pins, colliders, wrap offsets) and <out>_dbg.npz.
"""
import argparse
import collections
import heapq
import json
import math
import os
import re
import sys

import numpy as np
from scipy.spatial import cKDTree

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'model'))
sys.path.insert(0, HERE)
import jka  # noqa: E402
import skaio  # noqa: E402

K = 100.0 / 37.5                    # cm per GLM unit
NOT_BODY = re.compile(r'head|hair|eye|teeth|lash|beard', re.I)
LEG = re.compile(r'^[lr](femur|tibia|talus)', re.I)
ARM = re.compile(r'^[lr](clavical|humerus|radius|hand|thumb|finger)', re.I)
CAPS = [('lfemurYZ', 'ltibia'), ('rfemurYZ', 'rtibia'), ('ltibia', 'ltalus'), ('rtibia', 'rtalus'),
        ('lhumerus', 'lradius'), ('rhumerus', 'rradius'), ('lradius', 'lhand'), ('rradius', 'rhand'),
        ('lclavical', 'lhumerus'), ('rclavical', 'rhumerus')]
TORSO = [('pelvis', 'lower_lumbar'), ('lower_lumbar', 'upper_lumbar'), ('upper_lumbar', 'thoracic'), ('thoracic', 'cervical')]


def args():
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    A = ap.add_argument
    A('--glm', required=True)
    A('--gla', required=True)
    A('--surface', required=True, help='comma list of the garment surfaces')
    A('--out', required=True)
    A('--body', default='', help='comma list of body surfaces (default: every other surface but heads/hair)')
    A('--ride', default='', help='--surface entries wrapped onto the others instead of simulated')
    A('--freeze-pieces', default='', help="sim piece indices (the report's 'pieces') pinned whole on their own skinning")
    A('--pair-gap', type=float, default=2.5, help='cm: max median gap between the charts of a layer pair')
    A('--cover-max', type=float, default=10.0, help='cm: p95 gap up to which the smaller of a pair rides on the larger')
    A('--pin-band', type=float, default=0.0)
    A('--pin-z', type=float, default=None)
    A('--pin-dist', type=float, default=3.5)
    A('--pin-charts-above', type=float, default=None)
    A('--pin-leg-to', default='pelvis', help="bone for pinned particles' leg weight ('' keeps the source skinning)")
    A('--free-leg-keep', type=float, default=1.0, help='fraction of leg weight kept on free particles')
    A('--reach-scale', type=float, default=1.2)
    A('--reach-max', type=float, default=80.0)
    A('--drive-max', type=float, default=10.0, help='animDrive map at the pins')
    A('--drive-falloff', type=float, default=30.0, help='cm of geodesic distance per e-fold of the drive map')
    A('--drive-floor', type=float, default=1.0, help='animDrive map far from the pins')
    A('--cap-pct', type=float, default=50.0, help='percentile of limb vertex distances used as capsule radius')
    A('--thickness', type=float, default=1.5)
    A('--skeleton', default='_humanoid')
    A('--param', action='append', default=[], help='solver parameter key=value (codemp/rd-common/cloth/skirt_sim.h)')
    return ap.parse_args()


class UF:
    def __init__(self, n):
        self.p = list(range(n))

    def find(self, x):
        p = self.p
        while p[x] != x:
            p[x] = p[p[x]]; x = p[x]
        return x

    def union(self, a, b):
        ra, rb = self.find(a), self.find(b)
        if ra != rb:
            self.p[ra] = rb


def seg_dist(P, A, B):
    ab = B - A
    t = np.clip(((P - A) @ ab) / max(ab @ ab, 1e-12), 0, 1)
    return np.linalg.norm(P - (A + t[:, None] * ab), axis=1)


def capsule_mesh(pa, pb, r0, r1, edge):
    """closed capsule surface from pb (radius r1) to pa (radius r0), edges about `edge` cm, outward winding."""
    L = np.linalg.norm(pa - pb)
    axw = (pa - pb) / max(L, 1e-9)
    u = np.cross(axw, [0, 0, 1.0]) if abs(axw[2]) < 0.9 else np.cross(axw, [1.0, 0, 0])
    u /= np.linalg.norm(u); w_ = np.cross(axw, u)
    nseg = max(12, int(math.ceil(2 * math.pi * max(r0, r1) / edge)))
    prof = []
    nc1 = max(3, int(math.ceil(0.5 * math.pi * r1 / edge)))
    for k in range(1, nc1 + 1):
        ph = -0.5 * math.pi + 0.5 * math.pi * k / nc1
        prof.append((r1 * math.sin(ph), r1 * math.cos(ph)))
    ncy = max(1, int(math.ceil(L / edge)))
    for k in range(1, ncy):
        t = k / ncy
        prof.append((t * L, r1 * (1 - t) + r0 * t))
    nc0 = max(3, int(math.ceil(0.5 * math.pi * r0 / edge)))
    for k in range(0, nc0):
        ph = 0.5 * math.pi * k / nc0
        prof.append((L + r0 * math.sin(ph), r0 * math.cos(ph)))
    P = [pb - axw * r1]
    for z, rr in prof:
        for j in range(nseg):
            an = 2 * math.pi * j / nseg
            P.append(pb + axw * z + rr * (math.cos(an) * u + math.sin(an) * w_))
    P.append(pa + axw * r0)
    P = np.array(P)
    nr = len(prof); F = []

    def ring(i, j):
        return 1 + i * nseg + (j % nseg)
    for j in range(nseg):
        F.append((0, ring(0, j + 1), ring(0, j)))
    for i in range(nr - 1):
        for j in range(nseg):
            a_, b_, c_, d_ = ring(i, j), ring(i, j + 1), ring(i + 1, j + 1), ring(i + 1, j)
            F += [(a_, b_, c_), (a_, c_, d_)]
    top = len(P) - 1
    for j in range(nseg):
        F.append((top, ring(nr - 1, j), ring(nr - 1, j + 1)))
    F = np.array(F, np.int64)
    cen = P[F].mean(1); n_ = np.cross(P[F[:, 2]] - P[F[:, 0]], P[F[:, 1]] - P[F[:, 0]])
    tt = np.clip(((cen - pb) @ axw) / max(L, 1e-9), 0, 1)
    outv = cen - (pb + np.outer(tt * L, axw))
    if (np.einsum('ij,ij->i', n_, outv) > 0).mean() < 0.5:
        F = F[:, [0, 2, 1]]
    return P, F


def closest_on_tri(p, A_, B_, C_):
    """barycentrics of the point of triangle ABC closest to p (Ericson, Real-Time Collision Detection 5.1.5)."""
    ab, ac, ap_ = B_ - A_, C_ - A_, p - A_
    d1, d2 = ab @ ap_, ac @ ap_
    if d1 <= 0 and d2 <= 0:
        return np.array([1, 0, 0.])
    bp = p - B_; d3, d4 = ab @ bp, ac @ bp
    if d3 >= 0 and d4 <= d3:
        return np.array([0, 1, 0.])
    vc = d1 * d4 - d3 * d2
    if vc <= 0 and d1 >= 0 and d3 <= 0:
        v = d1 / (d1 - d3); return np.array([1 - v, v, 0])
    cp = p - C_; d5, d6 = ab @ cp, ac @ cp
    if d6 >= 0 and d5 <= d6:
        return np.array([0, 0, 1.])
    vb = d5 * d2 - d1 * d6
    if vb <= 0 and d2 >= 0 and d6 <= 0:
        ww = d2 / (d2 - d6); return np.array([1 - ww, 0, ww])
    va = d3 * d6 - d5 * d4
    if va <= 0 and (d4 - d3) >= 0 and (d5 - d6) >= 0:
        ww = (d4 - d3) / ((d4 - d3) + (d5 - d6)); return np.array([0, 1 - ww, ww])
    den = 1 / (va + vb + vc); v = vb * den; ww = vc * den
    return np.array([1 - v - ww, v, ww])


def main():
    a = args()
    rep = {}
    # ------------------------------------------------------------ skeleton
    gla = jka.read_gla(a.gla)
    names = [b['name'] for b in gla['bones']]
    NB = len(names)
    base = np.zeros((NB, 4, 4)); base[:, 3, 3] = 1
    for i, b in enumerate(gla['bones']):
        base[i, :3, :] = b['base']
    base_ns = np.zeros((NB, 4, 4)); base_ns[:, 3, 3] = 1
    for b in range(NB):
        u, _, vt = np.linalg.svd(base[b, :3, :3])
        R = u @ vt
        if np.linalg.det(R) < 0:
            R = -R
        base_ns[b, :3, :3] = R
        base_ns[b, :3, 3] = base[b, :3, 3] * K
    refInv = np.stack([np.linalg.inv(base_ns[b]).T for b in range(NB)]).astype(np.float32)
    borg = base[:, :3, 3] * K
    bi = names.index

    # ------------------------------------------------------------ GLM: garment surfaces and body
    g = jka.read_glm(a.glm)
    gsurf = [s for s in a.surface.split(',') if s]
    SD = {s['name']: d for s, d in zip(g['surfaces'], g['lods'][0])}
    missing = [s for s in gsurf if s not in SD]
    if missing:
        raise SystemExit('no such surface: %s' % missing)
    if a.body:
        bsurf = a.body.split(',')
    else:
        bsurf = [n for n, d in SD.items() if n not in gsurf and not n.startswith('*') and len(d['verts']) >= 10
                 and not NOT_BODY.search(n)]
    rep['body_surfaces'] = bsurf
    BODY = np.concatenate([np.array([v['co'] for v in SD[n]['verts']]) * K for n in bsurf])
    BDOM = np.array([SD[n]['brefs'][v['b'][int(np.argmax(v['w']))]] for n in bsurf for v in SD[n]['verts']])   # dominant bone
    btree = cKDTree(BODY)
    V, RT, owner, brefs = [], [], [], []
    for n in gsurf:
        d = SD[n]
        RT.append(np.array(d['tris'], np.int64).reshape(-1, 3) + len(V))
        owner += [len(brefs)] * len(d['verts']); V += d['verts']; brefs.append(d['brefs'])
    RT = np.concatenate(RT); owner = np.array(owner)
    RP = np.array([v['co'] for v in V]) * K
    RN = np.array([v['n'] for v in V])
    UV = np.array([v['uv'] for v in V])
    nR = len(V)

    # ------------------------------------------------------------ UV charts and layer pairs
    key = np.concatenate([np.round(RP * 100), np.round(UV * 4096)], 1).astype(np.int64)
    _, w = np.unique(key, axis=0, return_inverse=True); w = w.ravel()
    uf = UF(w.max() + 1)
    for t in w[RT]:
        uf.union(t[0], t[1]); uf.union(t[1], t[2])
    flab = np.array([uf.find(t[0]) for t in w[RT]])
    chart_ids = [r for r, _ in collections.Counter(flab).most_common()]
    ride_s = set(gsurf.index(n) for n in a.ride.split(',') if n)
    if a.ride and not ride_s <= set(range(len(gsurf))):
        raise SystemExit('--ride names a surface not in --surface')
    face_ride = np.isin(owner[RT[:, 0]], list(ride_s))
    ride_chart = {r: bool(face_ride[flab == r].mean() > 0.5) for r in chart_ids}
    chart_ids_all = chart_ids
    chart_ids = [r for r in chart_ids_all if not ride_chart[r]]
    fc = RP[RT].mean(1)
    bd, bix = btree.query(fc)
    outdir = fc - BODY[bix]; outdir /= np.maximum(np.linalg.norm(outdir, axis=1, keepdims=True), 1e-9)
    ctree = {r: cKDTree(fc[flab == r]) for r in chart_ids}
    nearest = {}
    for r in chart_ids:
        m = flab == r
        best = None
        for o in chart_ids:
            if o == r:
                continue
            dd, j = ctree[o].query(fc[m])
            gap = float(np.median(dd))
            if best is None or gap < best[0]:
                off = float(np.median(((fc[m] - fc[flab == o][j]) * outdir[m]).sum(1)))   # > 0: r lies outside o
                best = (gap, o, off, float(np.percentile(dd, 95)))                   # p95: how well o covers r
        nearest[r] = best
    cover_tol = 2 * a.pair_gap
    sim_chart, role, charts_rep = {}, {}, []
    for r in chart_ids:
        gap, o, off, _ = nearest[r] if nearest[r] else (np.inf, None, 0.0, np.inf)
        paired = o is not None and nearest[o][1] == r and min(gap, nearest[o][0]) <= a.pair_gap
        if not paired:
            sim_chart[r], role[r] = True, 'single'
            continue
        r_cov_by_o, o_cov_by_r = nearest[r][3], nearest[o][3]
        if r_cov_by_o <= cover_tol and o_cov_by_r <= cover_tol:
            # a slab or a matched pair: simulate the outer one; ties go to the one farther from the body
            score = off - nearest[o][2]
            if abs(score) < 1e-3:
                score = float(np.median(bd[flab == r]) - np.median(bd[flab == o]))
            sim_chart[r], role[r] = score > 0, 'outer' if score > 0 else 'inner'
        elif o_cov_by_r <= a.cover_max and o_cov_by_r < r_cov_by_o:
            sim_chart[r], role[r] = True, 'covers'          # r is the larger panel; o rides on it
        elif r_cov_by_o <= a.cover_max and r_cov_by_o < o_cov_by_r:
            sim_chart[r], role[r] = False, 'covered'
        else:
            sim_chart[r], role[r] = True, 'overlap'         # neither covers the other: both simulated
    for r in chart_ids_all:
        if ride_chart[r]:
            sim_chart[r], role[r], nearest[r] = False, 'ride', None
    for r in chart_ids_all:
        gap, o, off, cov = nearest[r] if nearest[r] else (np.inf, None, 0.0, np.inf)
        vs = np.unique(RT[flab == r])
        charts_rep.append(dict(tris=int((flab == r).sum()), verts=int(len(vs)), z=[round(float(RP[vs, 2].min()), 1), round(float(RP[vs, 2].max()), 1)],
                               body_dist_p50=round(float(np.median(bd[flab == r])), 2), nearest=(chart_ids_all.index(o) if o is not None else None),
                               gap=round(gap, 2), covered_p95=round(cov, 2), outside_by=round(off, 2), role=role[r], sim=bool(sim_chart[r])))
        if role[r] in ('outer', 'inner') and sim_chart[r] == sim_chart[o]:
            raise SystemExit('layer pair %d/%d: cannot tell which lies outside' % (chart_ids_all.index(r), chart_ids_all.index(o)))
    rep['charts'] = charts_rep

    # ------------------------------------------------------------ sim sheet: simulated charts welded by position
    simF = np.array([sim_chart[r] for r in flab])
    pk = np.round(RP * 100).astype(np.int64)
    uk, pinv = np.unique(pk, axis=0, return_inverse=True); pinv = pinv.ravel()
    sim_pid = np.unique(pinv[RT[simF]])
    pid2p = -np.ones(len(uk), np.int64); pid2p[sim_pid] = np.arange(len(sim_pid))
    T = pid2p[pinv[RT[simF]]]
    T = T[(T[:, 0] != T[:, 1]) & (T[:, 1] != T[:, 2]) & (T[:, 0] != T[:, 2])]
    _, keep = np.unique(np.sort(T, 1), axis=0, return_index=True); T = T[np.sort(keep)]
    N = len(sim_pid)
    pos = uk[sim_pid] / 100.0
    ev = collections.Counter()
    for t in T:
        for e in ((t[0], t[1]), (t[1], t[2]), (t[0], t[2])):
            ev[tuple(sorted(e))] += 1
    if max(ev.values()) > 2:
        raise SystemExit('non-manifold sim sheet (an edge on %d triangles)' % max(ev.values()))
    uf = UF(N)
    for (i, j) in ev:
        uf.union(i, j)
    piece = np.array([uf.find(i) for i in range(N)])
    rep['sim'] = dict(particles=int(N), tris=int(len(T)), pieces=sorted(collections.Counter(piece).values(), reverse=True),
                      edge_valence={str(k): v for k, v in collections.Counter(ev.values()).items()})
    skB = np.full((N, 4), -1, np.int32); skW = np.zeros((N, 4), np.float32)
    first = {}
    for r in range(nR):
        p = pid2p[pinv[r]]
        if p >= 0 and p not in first:
            first[p] = r
    for p, r in first.items():
        v = V[r]
        for j, (bb, ww) in enumerate(zip(v['b'], v['w'])):
            skB[p, j] = brefs[owner[r]][bb]; skW[p, j] = ww

    # ------------------------------------------------------------ pins, reach, drive
    dbody = btree.query(pos)[0]
    pinned = np.zeros(N, bool)
    if a.pin_band > 0:
        top = collections.defaultdict(lambda: -np.inf)
        for i in range(N):
            top[piece[i]] = max(top[piece[i]], pos[i, 2])
        pinned |= np.array([pos[i, 2] >= top[piece[i]] - a.pin_band for i in range(N)])
    if a.pin_z is not None:
        pinned |= (pos[:, 2] >= a.pin_z) & (dbody <= a.pin_dist)
    if a.pin_charts_above is not None:
        for r in chart_ids:
            if not sim_chart[r]:
                continue
            vs = np.unique(RT[flab == r])
            if RP[vs, 2].min() >= a.pin_charts_above:
                ps = pid2p[pinv[vs]]
                pinned[ps[ps >= 0]] = True
    order = [r for r, _ in collections.Counter(piece).most_common()]
    rep['pieces'] = [dict(index=k, particles=int((piece == r).sum()), centroid=pos[piece == r].mean(0).round(1).tolist()) for k, r in enumerate(order)]
    frozen = np.zeros(N, bool)
    for k in [int(x) for x in a.freeze_pieces.split(',') if x]:
        frozen |= piece == order[k]
    pinned |= frozen
    unpinned = set(piece) - set(piece[pinned])
    if unpinned:
        raise SystemExit('%d sim pieces have no pin (sizes %s)' % (len(unpinned), [int((piece == u).sum()) for u in unpinned]))
    moved = 0
    if a.pin_leg_to:
        tb = bi(a.pin_leg_to)
        for p in range(N):
            if frozen[p]:
                continue                       # frozen pieces keep the source skinning
            keep_leg = 0.0 if pinned[p] else a.free_leg_keep
            if keep_leg >= 1.0:
                continue
            legw = sum(float(skW[p, j]) for j in range(4) if skB[p, j] >= 0 and LEG.match(names[skB[p, j]]))
            if legw > 0:
                acc = collections.defaultdict(float)
                for j in range(4):
                    if skB[p, j] >= 0:
                        acc[int(skB[p, j])] += float(skW[p, j]) * (keep_leg if LEG.match(names[skB[p, j]]) else 1.0)
                acc[tb] += legw * (1.0 - keep_leg)
                items = sorted(acc.items(), key=lambda t: -t[1])[:4]
                tot = sum(w_ for _, w_ in items)
                items = [(b_, w_ / tot) for b_, w_ in items]
                skB[p] = -1; skW[p] = 0
                for j, (b_, w_) in enumerate(items):
                    skB[p, j] = b_; skW[p, j] = w_
                moved += 1
    nbr = collections.defaultdict(list)
    for (i, j) in ev:
        L = float(np.linalg.norm(pos[i] - pos[j])); nbr[i].append((j, L)); nbr[j].append((i, L))
    geo = np.full(N, np.inf); hq = [(0.0, int(i)) for i in np.where(pinned)[0]]
    for _, i in hq:
        geo[i] = 0
    heapq.heapify(hq)
    while hq:
        dd, i = heapq.heappop(hq)
        if dd > geo[i]:
            continue
        for j, L in nbr[i]:
            if dd + L < geo[j]:
                geo[j] = dd + L; heapq.heappush(hq, (dd + L, j))
    maxDist = np.where(pinned, 0.0, np.minimum(geo * a.reach_scale, a.reach_max)).astype(np.float32)
    animDrive = np.maximum(a.drive_floor, a.drive_max * np.exp(-geo / a.drive_falloff)).astype(np.float32)
    rep['pins'] = dict(pinned=int(pinned.sum()), free=int((~pinned).sum()), leg_weight_moved=moved, geo_cm_max=round(float(geo.max()), 1),
                       maxDist_p50_p90_max=np.percentile(maxDist[~pinned], [50, 90, 100]).round(1).tolist() if (~pinned).any() else [])

    # ------------------------------------------------------------ colliders
    segs = CAPS + TORSO
    D = np.stack([seg_dist(BODY, borg[bi(x)], borg[bi(y)]) for x, y in segs], 1)
    own = D.argmin(1)
    limb = np.array(['leg' if LEG.match(names[b]) or 'foot' in names[b].lower() or 'toe' in names[b].lower() else
                     'arm' if ARM.match(names[b]) else 'torso' for b in BDOM])
    capA, capB, capR, caprep = [], [], [], []
    for k, (x, y) in enumerate(CAPS):
        want = 'leg' if LEG.match(x) else 'arm'
        m = (own == k) & (limb == want)          # a hand resting on a thigh must not fatten the thigh
        r = float(np.percentile(D[m, k], a.cap_pct)) if m.sum() > 20 else 4.0
        capA.append(bi(x)); capB.append(bi(y)); capR.append(r)
        caprep.append('%s->%s r %.1f cm (%d verts)' % (x, y, r, m.sum()))
    col_P, col_T, col_B, mesh_rep, torso_r = [], [], [], [], []
    for k, (x, y) in enumerate(TORSO):
        kk = len(CAPS) + k
        A_, B_ = borg[bi(x)], borg[bi(y)]
        m = (own == kk) & (limb != 'arm')
        back = m & (BODY[:, 1] > (A_[1] + B_[1]) / 2)          # +Y = the back
        r = float(np.median(D[back, kk])) if back.sum() > 20 else float(np.median(D[m, kk]))
        Pm, Fm = capsule_mesh(A_, B_, r, r, 2.5)
        col_T.append(Fm + sum(len(q) for q in col_P)); col_P.append(Pm); col_B.append(np.full(len(Pm), bi(x))); torso_r.append(r)
        mesh_rep.append('%s->%s r %.1f cm (back verts %d): %d verts %d tris' % (x, y, r, back.sum(), len(Pm), len(Fm)))
    col_P = np.concatenate(col_P).astype(np.float32); col_T = np.concatenate(col_T).astype(np.uint32)
    col_skB = np.full((len(col_P), 4), -1, np.int32); col_skB[:, 0] = np.concatenate(col_B)
    col_skW = np.zeros((len(col_P), 4), np.float32); col_skW[:, 0] = 1
    rep['capsules'] = caprep
    rep['collider_mesh'] = mesh_rep
    inside = [seg_dist(pos, borg[bi(x)], borg[bi(y)]) < r + a.thickness for (x, y), r in zip(CAPS + TORSO, capR + torso_r)]
    inside = np.stack(inside, 1).any(1)
    rep['bind_inside_collider'] = dict(pinned=int((inside & pinned).sum()), free=int((inside & ~pinned).sum()))

    # ------------------------------------------------------------ render wrap
    vn = np.zeros_like(pos)
    fcs = np.cross(pos[T[:, 1]] - pos[T[:, 0]], pos[T[:, 2]] - pos[T[:, 0]])
    for k in range(3):
        np.add.at(vn, T[:, k], fcs)
    vn /= np.maximum(np.linalg.norm(vn, axis=1, keepdims=True), 1e-12)
    ttree = cKDTree(pos[T].mean(1))
    rt = np.zeros((nR, 3), np.uint32); rw = np.zeros((nR, 3), np.float32); ro = np.zeros(nR, np.float32); rs = np.ones(nR, np.float32)
    off = []
    for r in range(nR):
        p = pid2p[pinv[r]]
        if p >= 0:
            rt[r] = p; rw[r, 0] = 1; n_ = vn[p]
        else:
            best = None
            for ti in ttree.query(RP[r], k=12)[1]:
                bc = closest_on_tri(RP[r], *pos[T[ti]])
                q = bc @ pos[T[ti]]
                dd = np.linalg.norm(RP[r] - q)
                if best is None or dd < best[0]:
                    best = (dd, ti, bc, q)
            dd, ti, bc, q = best
            rt[r] = T[ti]; rw[r] = bc
            n_ = bc @ vn[T[ti]]; n_ /= np.linalg.norm(n_)
            ro[r] = float((RP[r] - q) @ n_) / K
            off.append(abs(ro[r] * K))
        rs[r] = 1.0 if RN[r] @ n_ >= 0 else -1.0
    rep['render'] = dict(verts=int(nR), on_particle=int(nR - len(off)), wrapped=len(off),
                         offset_cm_p50_p90_max=np.percentile(off, [50, 90, 100]).round(2).tolist() if off else [],
                         sign_negative=int((rs < 0).sum()))
    wrap = []
    for k, n in enumerate(gsurf):
        m = owner == k
        wrap.append((n, rt[m], rw[m], ro[m], rs[m]))

    # ------------------------------------------------------------ write
    cfg = (0.0, 0.0, -980.664978, 0.35, 0.0001, 1.0, 1.0, 1.0, 1.0, 0.035, 0.035)
    params = ['flareCone 0', 'thickness %g' % a.thickness, 'handThickness 1', 'tetherScale 1.05', 'maxDistScale 1',
              'gravityScale 1', 'animDriveMapMode 0'] + [p.replace('=', ' ') for p in a.param]
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    nbytes = skaio.write_ska(a.out, dict(unit_cm=K, ref_bone=bi('pelvis'), bone_names=names, refInv=refInv, pos=pos.astype(np.float32),
        tri=T.astype(np.uint32), maxDist=maxDist, animDrive=animDrive, skinB=skB, skinW=skW,
        col_pos=col_P, col_tri=col_T, col_skinB=col_skB, col_skinW=col_skW, capA=np.array(capA, np.int32), capB=np.array(capB, np.int32),
        capR=np.array(capR, np.float64), config=cfg, skeleton=a.skeleton, render_wrap=wrap, params='\n'.join(params) + '\n'))
    skaio.read_ska(a.out)
    rep.update(file=a.out, bytes=nbytes, params=params, args=vars(a))
    stem = os.path.splitext(a.out)[0]
    with open(stem + '_report.json', 'w') as f:
        json.dump(rep, f, indent=1)
    np.savez(stem + '_dbg.npz', pos=pos, tri=T, pinned=pinned, maxDist=maxDist, geo=geo, body=BODY)
    print(json.dumps({k: rep[k] for k in ('sim', 'pieces', 'pins', 'bind_inside_collider', 'render', 'bytes')}, indent=1))


if __name__ == '__main__':
    main()
