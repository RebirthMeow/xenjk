"""Write a render scene's baked probe GI (maps/<map>.xple, the renderer's r_scenePle) from the path tracer's probe bake.

The bake: in the game, with r_rt 1 on the render scene, `r_rtProbeGrid "x y z spacing nx ny nz"`, `r_rtReference 3`,
some hundreds of frames, then `rt_dumpAccum NAME` (NAME.pfm in the home's game folder). rt_reference.comp's probeMain
leaves eight texels a grid point in reading order (the image's top row first): 0..5 the light arriving about +x, -x,
+y, -y, +z, -z (irradiance / pi, the raster's ambient units before the exposure), 6 where the point stands (the share
of random rays whose first hit is a face's back, the share that miss, the mean hit distance).

The file is the FF7 Rebirth format vk_scene_ple.cpp reads (version 1) in scene units (one unit a "cm", the origin 0),
one environment a bake (--bake PFM GRID, in order: scene.frag takes the first whose grid holds a point, so a fine grid
over the play area goes first and a coarse one over the whole scene after it, and a point past the fine grid's edge
takes the coarse probes instead of the flat ambient). Each is a regular grid (hierarchy 1, one bound a cell with its 8
corner points). Each point's ambient cube: its colour the six directions' mean, its lobes their luminances (the format
holds one colour a point and six intensities, so a point lit red from one side and blue from above keeps one blended
colour). A point inside a solid (most of its rays meet backs) is left out of its cells (index -1); a cell with no point
left is left out of the grid (the next environment, else the flat ambient, lights it). The scale: the file's sun lux is
the r_sceneSun of the bake, so the probes scale with r_sceneSun from there (r_scenePle 1).

Occluders (--glb, the level's glTF): scene.frag weights each corner probe by whether one of its cell's occluder
triangles crosses the segment from the shaded point to it (pleVisible), so a probe behind a wall or a floor does not
light the surface in front (no light through thin walls). The triangles are the level's opaque render geometry (what
the bake's rays stop at; blends, cutouts and water are left out), simplified by vertex clustering at half the grid's
spacing and inset along the surface's inward normal by half that again (the shaded point lies on the real surface,
which the test does not skip: the inset keeps a surface's own occluder behind it). A simplified triangle that comes
within an eighth of the spacing of the real surface is dropped: on a part thinner than the inset (a bridge's deck, a
plank) it would cut faceted patches into the light of the surface it crosses. A cell keeps the triangles that
cross a segment between two of its kept corner points, the largest first, at most --cap (each costs 8 segment tests a
shaded point).

usage: xple_bake.py OUT.pk3 --map MAP --sun R_SCENESUN --bake PFM "x y z spacing nx ny nz" [--bake ...]
                    [--glb LEVEL.glb] [--inside 0.3] [--cap 16]
"""
import argparse
import struct
import sys
import zipfile
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))

LUM = np.array([0.2126, 0.7152, 0.0722])
CORNERS = np.array([[k & 1, (k >> 1) & 1, (k >> 2) & 1] for k in range(8)])
PAIRS = [(i, j) for i in range(8) for j in range(i + 1, 8)]


def read_pfm(path):
    with open(path, 'rb') as f:
        kind = f.readline().strip()
        w, h = map(int, f.readline().split())
        scale = float(f.readline())
        data = np.frombuffer(f.read(), dtype='<f4' if scale < 0 else '>f4')
    if kind != b'PF':
        raise SystemExit('%s: not an RGB PFM' % path)
    return data.reshape(h, w, 3)[::-1]      # (stored bottom row first)


def bake_env(pfm, grid, inside_share, floor):
    """one bake's probes and cells: positions and coefficients (the file's), the cells' corner points (-1 none)"""
    g = [float(v) for v in grid.split()]
    lo, sp, P = np.array(g[0:3]), g[3], np.array([int(v) for v in g[4:7]])
    if (P < 2).any() or (P > 255).any():
        raise SystemExit('grid %s: 2..255 points an axis' % grid)
    flat = read_pfm(pfm).reshape(-1, 3)
    count = int(P.prod())
    if len(flat) < count * 8:
        raise SystemExit('%s holds %d texels, the grid needs %d' % (pfm, len(flat), count * 8))
    tex = flat[:count * 8].reshape(count, 8, 3)
    if (tex[:, :7] < 0).any():
        raise SystemExit('%s has untraced texels in the grid (the bake did not cover it: r_rtProbeGrid differs?)' % pfm)
    lobes = np.maximum(tex[:, :6], floor)                       # +x -x +y -y +z -z (scene axes)
    inside = tex[:, 6, 0] >= inside_share
    lum = lobes @ LUM
    base = lobes.mean(1)
    # the format's axes are UE's (y mirrored): its +y lobe is the scene's -y
    pos = np.stack([lum[:, 0], lum[:, 3], lum[:, 4]], 1)
    neg = np.stack([lum[:, 1], lum[:, 2], lum[:, 5]], 1)
    coef = np.concatenate([base, pos, neg], 1).astype('<f4')
    zz, yy, xx = np.meshgrid(np.arange(P[2]), np.arange(P[1]), np.arange(P[0]), indexing='ij')
    q = lo + sp * np.stack([xx, yy, zz], -1).reshape(-1, 3)      # (point i: x fastest, as probeMain)
    n = P - 1
    cz, cy, cx = np.meshgrid(np.arange(n[2]), np.arange(n[1]), np.arange(n[0]), indexing='ij')
    cell = np.stack([cx, cy, cz], -1).reshape(-1, 3)              # cell c: x fastest
    ci = cell[:, None, :] + CORNERS[None]                         # [cells, 8, xyz]
    corner = ci[..., 2] * P[1] * P[0] + ci[..., 1] * P[0] + ci[..., 0]
    corner = np.where(inside[corner], -1, corner)
    return {'lo': lo, 'sp': sp, 'P': P, 'n': n, 'q': q, 'coef': coef, 'cell': cell, 'corner': corner,
            'inside': inside, 'lum': lum, 'pfm': pfm}


def level_triangles(glb):
    """the glTF's opaque render triangles in scene units (Quake axes): [tris, 3, 3]"""
    import gltfio
    import levelport as lp
    doc = gltfio.Document(glb)
    upm = float(doc.doc.get('asset', {}).get('extras', {}).get('levelport', {}).get('units_per_metre',
                                                                                 lp.UNITS_PER_METRE))
    lod_only = set()
    for mesh in doc.doc.get('meshes', []):
        lod_only.update((mesh.get('extras') or {}).get('lp_lods', []))
    out = []
    for i, nd, m, chain in doc.walk():
        if 'mesh' not in nd or nd['mesh'] in lod_only:
            continue
        if any((doc.nodes[c].get('extras') or {}).get('lp') == lp.ROLE_IGNORE for c in chain + (i,)):
            continue
        if (nd.get('extras') or {}).get('lp', lp.ROLE_RENDER) != lp.ROLE_RENDER:
            continue
        prims = [p for p in doc.doc['meshes'][nd['mesh']]['primitives'] if p.get('mode', 4) == 4]
        for (pos, _, _, tris, _), raw in zip(doc.primitives(nd['mesh']), prims):
            mat = doc.materials[raw['material']] if 'material' in raw else {}
            if (mat.get('extras') or {}).get('lp_water') or mat.get('alphaMode', 'OPAQUE') != 'OPAQUE' or not len(tris):
                continue
            w = lp.gltf_to_q3(pos @ m[:3, :3].T + m[:3, 3], upm)
            t = w[tris]
            if np.linalg.det(m[:3, :3]) < 0:     # a mirrored instance: its winding flips
                t = t[:, [0, 2, 1]]
            out.append(t)
    return np.concatenate(out) if out else np.zeros((0, 3, 3))


def simplify(tris, cell, inset):
    """vertex clustering at `cell` units, each cluster's point moved `inset` along its inward (area-weighted) normal;
    degenerate and repeated triangles dropped"""
    v = tris.reshape(-1, 3)
    fn = np.cross(tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0])  # (length: twice the area)
    key = np.floor(v / cell).astype(np.int64)
    uk, inv = np.unique(key, axis=0, return_inverse=True)
    inv = inv.reshape(-1)
    k = len(uk)
    rep = np.zeros((k, 3))
    np.add.at(rep, inv, v)
    rep /= np.bincount(inv, minlength=k)[:, None]
    nrm = np.zeros((k, 3))
    np.add.at(nrm, inv, np.repeat(fn, 3, axis=0))
    ln = np.linalg.norm(nrm, axis=1)
    # (normals that cancel, a thin two-sided plate collapsed into one cluster: no inset, the plate stays in the middle)
    nrm = np.where(ln[:, None] > 1e-9, nrm / np.maximum(ln, 1e-9)[:, None], 0.0)
    rep -= nrm * inset
    t = inv.reshape(-1, 3)
    t = t[(t[:, 0] != t[:, 1]) & (t[:, 1] != t[:, 2]) & (t[:, 0] != t[:, 2])]
    t = t[np.unique(np.sort(t, axis=1), axis=0, return_index=True)[1]]
    out = rep[t]
    area = np.linalg.norm(np.cross(out[:, 1] - out[:, 0], out[:, 2] - out[:, 0]), axis=1)
    return out[area > 1e-3]


def clear_of_surface(cand, ref, gap):
    """the candidates whose corners, edge midpoints and centre all stand at least `gap` from the surface (the reference
    mesh's vertices and triangle centres): a coarse triangle that passes through or along a real surface (a thin plate
    collapsed to its middle, a cluster pulled across a thin part) would cut a hard-edged, faceted patch into the light
    of the points it crosses (pleVisible is a yes or no per corner)"""
    from scipy.spatial import cKDTree
    tree = cKDTree(np.concatenate([ref.reshape(-1, 3), ref.mean(1)]))
    mid = (cand + cand[:, [1, 2, 0]]) / 2
    probe = np.concatenate([cand, mid, cand.mean(1)[:, None]], axis=1)     # [cand, 7, 3]
    dist, _ = tree.query(probe.reshape(-1, 3))
    return dist.reshape(len(cand), -1).min(1) >= gap


def segments_hit(tris, a, b):
    """[tris, segments]: whether triangle t crosses segment a->b (Moller-Trumbore, as scene.frag's pleVisible)"""
    d = b - a
    ln = np.linalg.norm(d, axis=1)
    d = d / ln[:, None]
    v0 = tris[:, None, 0]
    e1, e2 = tris[:, None, 1] - v0, tris[:, None, 2] - v0
    p = np.cross(d[None], e2)
    det = np.einsum('tsk,tsk->ts', e1, p)
    ok = np.abs(det) >= 1e-6
    inv = 1.0 / np.where(ok, det, 1.0)
    s = a[None] - v0
    u = np.einsum('tsk,tsk->ts', s, p) * inv
    qv = np.cross(s, e1)
    v = np.einsum('sk,tsk->ts', d, qv) * inv
    h = np.einsum('tsk,tsk->ts', e2, qv) * inv
    return ok & (u >= 0) & (u <= 1) & (v >= 0) & (u + v <= 1) & (h >= 1e-6) & (h < ln[None])


def bin_cells(env, tris):
    """{cell: [triangle]} for the triangles whose bounds overlap a cell of the grid"""
    lo, sp, n = env['lo'], env['sp'], env['n']
    tl = np.floor((tris.min(1) - lo) / sp).astype(int)
    th = np.floor((tris.max(1) - lo) / sp).astype(int)
    keep = np.nonzero((th >= 0).all(1) & (tl < n).all(1))[0]
    tl, th = np.clip(tl[keep], 0, n - 1), np.clip(th[keep], 0, n - 1)
    bins = {}
    one = (tl == th).all(1)
    cell = (tl[:, 2] * n[1] + tl[:, 1]) * n[0] + tl[:, 0]
    for c, t in zip(cell[one], keep[one]):
        bins.setdefault(int(c), []).append(int(t))
    for k in np.nonzero(~one)[0]:
        for z in range(tl[k, 2], th[k, 2] + 1):
            for y in range(tl[k, 1], th[k, 1] + 1):
                for x in range(tl[k, 0], th[k, 0] + 1):
                    bins.setdefault(int((z * n[1] + y) * n[0] + x), []).append(int(keep[k]))
    return bins


def occluders(env, cand, ref, cap, samples=24):
    """per cell, the candidate triangles (the coarse, inset mesh) that best stand in for the reference (the finer,
    surface-true mesh) on the cell's segments: between two kept corners, and from points on the reference surface in
    the cell (1 unit off it) to each kept corner. Greedy: each step takes the triangle blocking the most segments the
    reference blocks, less twice the clear ones it would block, until none gains or the cap is reached. A triangle that
    would leave a surface point with no corner in sight is never taken: scene.frag lights such a point with the flat
    ambient (its probes' weights sum to 0), a harder step than the light it would keep out"""
    cb, rb = bin_cells(env, cand), bin_cells(env, ref)
    rarea = np.linalg.norm(np.cross(ref[:, 1] - ref[:, 0], ref[:, 2] - ref[:, 0]), axis=1)
    rnrm = np.cross(ref[:, 1] - ref[:, 0], ref[:, 2] - ref[:, 0]) / np.maximum(rarea, 1e-9)[:, None]
    rng = np.random.default_rng(0)
    stride = np.array([1, env['P'][0], env['P'][0] * env['P'][1]])
    per_cell, capped = {}, 0
    for c, ct in cb.items():
        corner = env['corner'][c]
        valid = np.nonzero(corner >= 0)[0]
        if not len(valid):
            continue
        pts = env['q'][(env['cell'][c][None] + CORNERS) @ stride]
        a = [pts[i] for i, j in PAIRS if corner[i] >= 0 and corner[j] >= 0]
        b = [pts[j] for i, j in PAIRS if corner[i] >= 0 and corner[j] >= 0]
        owner = [-1] * len(a)        # the surface sample a segment starts from (-1: between corners)
        rt = np.array(rb.get(c, []), dtype=int)
        if len(rt):
            pick = rt if len(rt) <= samples else rng.choice(rt, samples, replace=False, p=rarea[rt] / rarea[rt].sum())
            for si, t in enumerate(pick):
                o = ref[t].mean(0) + rnrm[t]
                a += [o] * len(valid)
                b += list(pts[valid])
                owner += [si] * len(valid)
        if not a:
            continue
        a, b = np.array(a), np.array(b)
        truth = segments_hit(ref[rt], a, b).any(0) if len(rt) else np.zeros(len(a), bool)
        if not truth.any():
            continue
        ct = np.array(ct)
        H = segments_hit(cand[ct], a, b)                  # [candidates, segments]
        owner = np.array(owner)
        G = (owner[None] == np.arange(owner.max() + 1)[:, None]).astype(np.int32)   # [samples, segments]
        covered, sel = np.zeros(len(a), bool), []
        while len(sel) < cap:
            gain = (H & truth & ~covered).sum(1) - 2 * (H & ~truth & ~covered).sum(1)
            if len(G):
                sight = (~(covered[None] | H)).astype(np.int32) @ G.T       # [candidates, samples]: corners left in view
                gain = np.where((sight == 0).any(1), -1, gain)
            k = int(np.argmax(gain))
            if gain[k] <= 0:
                break
            sel.append(int(ct[k]))
            covered |= H[k]
        if len(sel) == cap and ((H & truth & ~covered).sum(1) - 2 * (H & ~truth & ~covered).sum(1)).max() > 0:
            capped += 1
        if sel:
            per_cell[c] = sel
    used = sorted({t for s in per_cell.values() for t in s})
    remap = {t: k for k, t in enumerate(used)}
    return cand[used], {c: [remap[t] for t in s] for c, s in per_cell.items()}, capped


def env_bytes(env, occ_tris, occ_cells):
    """the environment's header and arrays (vk_scene_ple.cpp's layout); cells with no kept corner are left out"""
    count, cells = len(env['q']), len(env['cell'])
    live = (env['corner'] >= 0).any(1)
    bound_of = np.full(cells, 0xffffffff, dtype=np.uint64)
    bound_of[live] = np.arange(int(live.sum()))
    bounds = np.concatenate([env['corner'][live], env['cell'][live], np.ones((int(live.sum()), 1), int)], 1)
    ranges, table = [], []
    for c in np.nonzero(live)[0]:
        s = occ_cells.get(int(c), [])
        ranges.append((len(table) << 8) | len(s))
        table += s
    ue = np.array([1, -1, 1])
    posw = np.concatenate([env['q'] * ue, np.zeros((count, 1))], 1).astype('<f4')
    tris = (occ_tris * ue).astype('<f4').reshape(-1, 9)
    lo, sp, n = env['lo'], env['sp'], env['n']
    M = np.zeros((4, 4))
    M[0, 0], M[1, 1], M[2, 2], M[3, 3] = 1 / sp, -1 / sp, 1 / sp, 1
    M[3, 0], M[3, 1], M[3, 2] = -lo[0] / sp, -lo[1] / sp, -lo[2] / sp
    f = struct.pack('<3f', 0, 0, 0) + struct.pack('<4I', *n, 1) + struct.pack('<16f', *M.flatten())
    f += struct.pack('<5I', count, len(bounds), cells, len(tris), len(bounds) + len(table))
    f += posw.tobytes() + env['coef'].tobytes() + bounds.astype('<i4').tobytes()
    f += bound_of.astype('<u4').tobytes() + tris.tobytes()
    f += np.array(ranges + table, dtype='<u4').tobytes()
    return f, int(live.sum())


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('out')
    ap.add_argument('--map', required=True)
    ap.add_argument('--sun', type=float, required=True, help='the r_sceneSun of the bake')
    ap.add_argument('--bake', nargs=2, action='append', required=True, metavar=('PFM', 'GRID'),
                    help='a bake\'s dump and its r_rtProbeGrid; one environment each, the first wins where they overlap')
    ap.add_argument('--glb', help='the level\'s glTF: its opaque geometry becomes the cells\' occluder triangles')
    ap.add_argument('--inside', type=float, default=0.3, help='a point whose rays meet backs this often is inside')
    ap.add_argument('--floor', type=float, default=1e-4, help='the least light a lobe keeps')
    ap.add_argument('--cap', type=int, default=16, help='the most occluder triangles a cell (at most 255)')
    a = ap.parse_args()
    if len(a.bake) > 4:
        raise SystemExit('at most 4 environments (vk_scene_ple.cpp)')
    level = level_triangles(a.glb) if a.glb else None
    if level is not None:
        print('%s: %d opaque triangles' % (a.glb, len(level)))
    body = b''
    for k, (pfm, grid) in enumerate(a.bake):
        env = bake_env(pfm, grid, a.inside, a.floor)
        occ_tris, occ_cells, capped, dropped = np.zeros((0, 3, 3)), {}, 0, 0
        if level is not None:
            cand = simplify(level, env['sp'] / 2, env['sp'] / 4)
            ref = simplify(level, env['sp'] / 8, 0.0)
            near = ~clear_of_surface(cand, ref, env['sp'] / 8)
            cand, dropped = cand[~near], int(near.sum())
            occ_tris, occ_cells, capped = occluders(env, cand, ref, min(a.cap, 255))
        blob, live = env_bytes(env, occ_tris, occ_cells)
        body += blob
        per = np.array([len(s) for s in occ_cells.values()] or [0])
        print('environment %d (%s): %d points (%d inside), %d of %d cells kept, light %.4f .. %.4f (median %.4f); '
              '%d occluder triangles in %d cells (mean %.1f, max %d, %d capped at %d; %d candidates too near the surface)' % (
                  k, grid, len(env['q']), int(env['inside'].sum()), live, len(env['cell']), float(env['lum'].min()),
                  float(env['lum'].max()), float(np.median(env['lum'][~env['inside']])), len(occ_tris), len(occ_cells),
                  per.mean(), per.max(), capped, a.cap, dropped))
    f = bytearray(b'XPLE') + struct.pack('<II', 1, len(a.bake)) + struct.pack('<5f', 0, 0, 0, 1.0, a.sun) + body
    with zipfile.ZipFile(a.out, 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('maps/%s.xple' % a.map, bytes(f))
    print('-> %s' % a.out)


if __name__ == '__main__':
    main()
