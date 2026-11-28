"""colpatch.py -- patch a built level port's collision BSP in place: water volumes from the render scene's water, and
stair hulls whose steep faces the player cannot climb clipped to a walkable slope. No compile; the pack's other
members are copied as they are.

    python tools/levelport/colpatch.py <in map.pk3> <out map.pk3> [--map NAME]
        [--water <scene.pk3>]            water brushes under the scene's flat water (materials.json beside the pack)
        [--steep-shapes collision.json --steep-names stairs --origin X Y Z]
                                         clip the steep faces of the convex shapes whose names match
        [--box x0 y0 x1 y1]              (game units) only water inside (default: the playerclip brushes' extent)
        [--report out.json]

Water. The render scene draws the water (w3scene.py: the water material, kind 'water' in materials.json); the
collision had no water contents, so pmove walked the bed. Every flat water triangle (its corners within 0.5 u) is
rasterised on a 16 u grid (a cell is wet when its centre is inside); sloped ones (falls, rapids) are left out and
counted. Per wet cell the player-solid intervals over the cell centre (levelcheck.solid_intervals) decide: a solid
spanning the level (quay, wall, hull) keeps the cell dry; else the bed is the highest top under the level, and the
water runs from the level down to WATER_UNDER u under the bed. Cells merge into boxes of one level whose bottom stays
inside every column's bed solid (above any free space under it: a cellar under the bed never gets water). A body of one
level (cells connected on the grid) with no cell OPEN_SKY u clear above it lies under floors and roofs all over (the
scene's water planes under buildings) and stays dry. Each box is
an axial brush (sides -X +X -Y +Y -Z +Z, CM_BoundBrush's order) with a water shader (JKA CONTENTS_WATER 0x4 |
TRANSLUCENT), appended after every existing brush (brush numbers the fogs and the sky use keep), and listed in every
leaf the node walk of its box (+-1 u, colmerge's pad) reaches. Stock pmove then swims (waterlevel, sounds, the view
under water, drowning).

Steep faces. Witcher 3's stair collision is authored convex hulls, one per run of steps; a hull's front is a face of
45-60 degrees (normal z 0.55-0.65 here) up to the first tread line. JKA walks normals >= 0.7 and steps only vertical
risers: on a steep face no step lands (PM_StepSlideMove lands on the steep plane and refuses it), so the stairs stop the
player at any step height (g_moveStyle 0's 18 u and CPM's 22 u alike). Each up-facing side with 0.1 < nz < 0.7 of a
matched hull is cut by a plane hinged on the face's lowest edge, turned up to normal z STEEP_TO: material is only
removed (a vertical lip under the hinge is a step). The brush's bevels are rebuilt (q3map2 AddBrushBevels: axial
first, then edge bevels), its sides appended and pointed to; its bounds only shrink, so its leaves stay right.

Writes the pack with the patched BSP (the other members copied), its sha256 into the report."""
import argparse
import hashlib
import json
import re
import shutil
import sys
import time
import zipfile
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import colbsp  # noqa: E402
from colbsp import (BRUSH, L_BRUSHES, L_BRUSHSIDES, L_LEAFBRUSHES, L_LEAFS, L_MODELS, L_NODES, L_PLANES,  # noqa: E402
                    L_SHADERS, LEAF, MODEL, NODE, PLANE, SHADER, SIDE)

CONTENTS_SOLID, CONTENTS_WATER, CONTENTS_PLAYERCLIP = 0x1, 0x4, 0x10
CONTENTS_TRANSLUCENT = 0x80000000
MATERIAL_WATER = 13                 # codemp/game/surfaceflags.h (surfaceFlags & 0x1f)
CELL = 16.0
WATER_UNDER = 8.0                   # u the water reaches under the bed (into the bed's solid)
FLAT = 0.5                          # u: a water triangle whose corners are within this is flat
MIN_BODY_M2 = 2.0                   # flat water bodies (one level) smaller than this are left out (cups, buckets)
NO_BED_DEPTH = 512.0                # a wet cell with nothing under it: water this deep
OPEN_SKY = 1600.0                   # u clear over a cell that counts as open sky (a body with none stays dry)
STEEP = (0.1, 0.7)
STEEP_TO = 0.75                     # the clip plane's normal z (MIN_WALK_NORMAL 0.7)
STEEP_FACING = 0.5                  # a steep face is clipped when it faces the hull's downhill this much (cos)
UPM = 37.5


# ------------------------------------------------------------------------------------------------ brushes, planes

class Patch:
    """The BSP and what is appended to it: planes, sides, brushes, a shader; per-brush side rewrites."""

    def __init__(self, b):
        self.b = b
        self.shaders = b.lump(L_SHADERS, SHADER)
        self.planes = b.lump(L_PLANES, PLANE)
        self.brushes = b.lump(L_BRUSHES, BRUSH).copy()
        self.sides = b.lump(L_BRUSHSIDES, SIDE)
        self.new_planes, self.new_sides, self.new_brushes, self.new_shaders = [], [], [], []
        self.bevel = int(np.nonzero([s.split(b'\0')[0].lower() == b'noshader' for s in self.shaders['name']])[0][0])

    def shader(self, name, surface_flags, content_flags):
        content_flags = content_flags - (1 << 32) if content_flags >= 1 << 31 else content_flags     # (int32 lump)
        for i, s in enumerate(self.shaders):
            if s['name'].split(b'\0')[0] == name.encode() and s['content_flags'] == content_flags:
                return i
        self.new_shaders.append((name.encode(), surface_flags, content_flags))
        return len(self.shaders) + len(self.new_shaders) - 1

    def plane(self, n, d):
        self.new_planes.append((np.asarray(n, np.float32), np.float32(d)))
        return len(self.planes) + len(self.new_planes) - 1

    def add_sides(self, sides):
        """[(normal, dist, shader)] -> (first side, count)"""
        first = len(self.sides) + len(self.new_sides)
        for n, d, sh in sides:
            self.new_sides.append((self.plane(n, d), sh, -1))
        return first, len(sides)

    def brush_planes(self, i):
        br = self.brushes[i]
        s = self.sides[br['first_side']:br['first_side'] + br['num_sides']]
        p = self.planes[s['plane']]
        return p['normal'].astype(np.float64), p['dist'].astype(np.float64), s['shader'].copy()

    def lumps(self):
        sh = np.concatenate([self.shaders, np.array(self.new_shaders, SHADER)])
        pl = np.zeros(len(self.new_planes), PLANE)
        if self.new_planes:
            pl['normal'] = [n for n, _ in self.new_planes]
            pl['dist'] = [d for _, d in self.new_planes]
        planes = np.concatenate([self.planes, pl])
        sides = np.concatenate([self.sides, np.array(self.new_sides, SIDE)])
        brushes = np.concatenate([self.brushes, np.array(self.new_brushes, BRUSH)])
        return {L_SHADERS: sh, L_PLANES: planes, L_BRUSHSIDES: sides, L_BRUSHES: brushes}


def axial_box_sides(lo, hi, sh):
    return [((-1, 0, 0), -lo[0], sh), ((1, 0, 0), hi[0], sh), ((0, -1, 0), -lo[1], sh), ((0, 1, 0), hi[1], sh),
            ((0, 0, -1), -lo[2], sh), ((0, 0, 1), hi[2], sh)]


def polygons(N, D, eps=0.01):
    import q3bsp
    return q3bsp.brush_polygons(list(zip(N, D)), eps)


def rebevel(N, D, S, bevel_shader):
    """A brush's real sides (bevels dropped) with q3map2's bevels (AddBrushBevels): the six axial sides at the bounds
    first, -X +X -Y +Y -Z +Z (an axial real side at the bound takes its slot), then the edge bevels. -> [(n, d, sh)]"""
    real = [(n, d, s) for n, d, s in zip(N, D, S) if s != bevel_shader]
    polys = polygons([r[0] for r in real], [r[1] for r in real])
    keep = [(r, p) for r, p in zip(real, polys) if p is not None and len(p) >= 3]
    pts = np.concatenate([p for _, p in keep])
    lo, hi = pts.min(0), pts.max(0)
    out = []
    for ax in range(3):
        for sgn in (-1, 1):
            n = np.zeros(3)
            n[ax] = sgn
            d = hi[ax] if sgn > 0 else -lo[ax]
            hit = [r for r, _ in keep if np.array_equal(np.asarray(r[0], np.float64), n)]
            out.append((n, d, hit[0][2] if hit else bevel_shader))
    out += [(r[0], r[1], r[2]) for r, _ in keep if not any(np.array_equal(np.asarray(r[0], np.float64), o[0])
                                                          for o in out[:6])]
    windings = [p for _, p in keep]
    for w in windings:
        for j in range(len(w)):
            v = w[j] - w[(j + 1) % len(w)]
            ln = np.linalg.norm(v)
            if ln < 0.5:
                continue
            v = v / ln
            if np.any(np.abs(np.abs(v) - 1) < 1e-6):
                continue
            for ax in range(3):
                for sgn in (-1, 1):
                    a = np.zeros(3)
                    a[ax] = sgn
                    n = np.cross(v, a)
                    nl = np.linalg.norm(n)
                    if nl < 0.5:
                        continue
                    n /= nl
                    d = float(w[j] @ n)
                    if any(np.allclose(o[0], n, atol=1e-5) and abs(o[1] - d) < 0.01 for o in out):
                        continue
                    ok = True
                    for w2 in windings:
                        dd = w2 @ n - d
                        if (dd > 0.1).any() or dd.min() > -0.1:
                            ok = False
                            break
                    if ok:
                        out.append((n, d, bevel_shader))
    return out


# ------------------------------------------------------------------------------------------------ water

def scene_water(scene_pk3):
    """The water-material triangles the scene draws (n, 3, 3) in game units"""
    import levelcheck
    meshes, lods, parts, mats, inst, read_I, read_V = levelcheck.scene_source(scene_pk3)
    recs = json.loads(Path(str(scene_pk3).split(',')[0]).with_name('materials.json').read_text(encoding='utf-8'))
    water = [m['index'] for m in recs if m.get('kind') == 'water']
    wp = np.nonzero(np.isin(parts['mi'], water))[0]
    sel = []
    for mi in np.unique(inst['mesh']):
        lod = lods[meshes[mi]['lod']]
        rng = np.arange(lod['part'], lod['part'] + lod['npart'])
        sel += [(mi, k) for k in rng[np.isin(rng, wp)]]
    ks = [k for _, k in sel]
    if not ks:
        return np.zeros((0, 3, 3))
    I = read_I(levelcheck.merged_ranges(parts['fi'][ks], parts['ni'][ks]))
    spans = [I.span(parts[k]['fi'], parts[k]['ni']).astype(np.int64) + parts[k]['vo'] for k in ks]
    V = read_V(levelcheck.merged_ranges([int(x.min()) for x in spans], [int(x.max() - x.min() + 1) for x in spans]))
    T = []
    for (mi, _), ix in zip(sel, spans):
        pos = V[ix]['pos'].reshape(-1, 3, 3).astype(np.float64)
        for M in inst['m'][inst['mesh'] == mi].reshape(-1, 3, 4).astype(np.float64):
            T.append(np.einsum('ij,ntj->nti', M[:, :3], pos) + M[:, 3])
    return np.concatenate(T)


def rasterise(T, lo, nx, ny):
    """level per cell (NaN dry) from flat triangles; the highest where several cover a cell"""
    lev = np.full((ny, nx), np.nan)
    for t in T:
        z = round(float(t[:, 2].mean()) * 8) / 8
        i0 = max(int(np.ceil((t[:, 0].min() - lo[0]) / CELL - 0.5)), 0)
        i1 = min(int(np.floor((t[:, 0].max() - lo[0]) / CELL - 0.5)), nx - 1)
        j0 = max(int(np.ceil((t[:, 1].min() - lo[1]) / CELL - 0.5)), 0)
        j1 = min(int(np.floor((t[:, 1].max() - lo[1]) / CELL - 0.5)), ny - 1)
        if i1 < i0 or j1 < j0:
            continue
        X, Y = np.meshgrid(lo[0] + (np.arange(i0, i1 + 1) + 0.5) * CELL, lo[1] + (np.arange(j0, j1 + 1) + 0.5) * CELL)
        a, b, c = t[0, :2], t[1, :2], t[2, :2]

        def side(p, q):
            return (q[0] - p[0]) * (Y - p[1]) - (q[1] - p[1]) * (X - p[0])
        s1, s2, s3 = side(a, b), side(b, c), side(c, a)
        inside = ((s1 >= 0) & (s2 >= 0) & (s3 >= 0)) | ((s1 <= 0) & (s2 <= 0) & (s3 <= 0))
        sub = lev[j0:j1 + 1, i0:i1 + 1]
        sub[inside] = np.fmax(sub[inside], z)
    return lev


def water_boxes(p, T, box, report, debug=None):
    """Water boxes (lo, hi) in game units from the scene's water triangles T"""
    import levelcheck
    z = T[..., 2]
    flat = np.ptp(z, 1) < FLAT
    area = 0.5 * np.abs(np.cross(T[:, 1] - T[:, 0], T[:, 2] - T[:, 0])[:, 2]) / UPM ** 2
    inb = ((T[..., 0].max(1) >= box[0]) & (T[..., 0].min(1) <= box[2]) & (T[..., 1].max(1) >= box[1]) &
           (T[..., 1].min(1) <= box[3]))
    report['water_triangles'] = int(len(T))
    report['water_sloped_m2_in_box'] = round(float(area[~flat & inb].sum()), 1)
    sl = ~flat & inb
    if sl.any():
        c = T[sl].mean(1)
        report['water_sloped_where'] = [[round(float(v), 0) for v in c.min(0)], [round(float(v), 0) for v in c.max(0)]]
    # bodies: flat triangles grouped by level (within 1 u); a body under MIN_BODY_M2 is left out
    F = T[flat & inb]
    fa = area[flat & inb]
    lv = np.round(F[:, :, 2].mean(1))
    keepf = np.zeros(len(F), bool)
    bodies = []
    for L in np.unique(lv):
        s = np.abs(lv - L) <= 1
        if fa[s].sum() >= MIN_BODY_M2:
            keepf |= s & (lv == L)
            bodies.append((float(L), round(float(fa[s & (lv == L)].sum()), 1)))
    report['water_levels'] = bodies
    F = F[keepf]
    lo = np.floor(np.array(box[:2]) / CELL) * CELL
    nx, ny = int(np.ceil((box[2] - lo[0]) / CELL)), int(np.ceil((box[3] - lo[1]) / CELL))
    lev = rasterise(F, lo, nx, ny)
    wet = ~np.isnan(lev)
    report['water_cells_drawn'] = int(wet.sum())
    # the player-solid brushes near wet cells (a 256 u coarse mask), their intervals over the cells
    b = p.b
    sb_all = brush_bounds(p)
    mn, mx = sb_all[0], sb_all[1]
    co = 16
    cwet = np.zeros(((ny + co - 1) // co + 2, (nx + co - 1) // co + 2), bool)
    jj, ii = np.nonzero(wet)
    cwet[jj // co + 1, ii // co + 1] = True
    ci0 = np.clip(((mn[:, 0] - lo[0]) // (CELL * co)).astype(np.int64) + 1, 0, cwet.shape[1] - 1)
    ci1 = np.clip(((mx[:, 0] - lo[0]) // (CELL * co)).astype(np.int64) + 1, 0, cwet.shape[1] - 1)
    cj0 = np.clip(((mn[:, 1] - lo[1]) // (CELL * co)).astype(np.int64) + 1, 0, cwet.shape[0] - 1)
    cj1 = np.clip(((mx[:, 1] - lo[1]) // (CELL * co)).astype(np.int64) + 1, 0, cwet.shape[0] - 1)
    S = np.cumsum(np.cumsum(np.pad(cwet, ((1, 0), (1, 0))).astype(np.int64), 0), 1)
    hits = S[cj1 + 1, ci1 + 1] - S[cj0, ci1 + 1] - S[cj1 + 1, ci0] + S[cj0, ci0]
    solid = sb_all[4]
    near = np.nonzero((hits > 0) & solid & (mx[:, 2] >= np.nanmin(lev) - 4096))[0]
    report['water_brushes_considered'] = int(len(near))

    class B:
        planes = p.planes
        brushsides = p.sides
    sb = (mn[near], mx[near], sb_all[2][near], sb_all[3][near])
    t0 = time.time()
    cell, zb, zt = levelcheck.solid_intervals(B, sb, lo, nx, ny)
    report['water_intervals_seconds'] = round(time.time() - t0, 1)
    # per wet cell: dry if a solid spans the level; bed; the bed solid's bottom when free space lies under it
    # (intervals are sorted by cell then height and disjoint: the last one under the level is the bed)
    flat_lev = lev.ravel()
    wc = np.nonzero(wet.ravel())[0]
    pos = np.searchsorted(wc, cell)
    pos[pos >= len(wc)] = 0
    mine = wc[pos] == cell
    cell, zb, zt, pos = cell[mine], zb[mine], zt[mine], pos[mine]
    L = flat_lev[cell]
    span = np.zeros(len(wc), bool)
    span[pos[(zb < L - 0.5) & (zt > L + 0.5)]] = True
    under = zt <= L + 0.5
    last = np.full(len(wc), -1)
    np.maximum.at(last, pos[under], np.nonzero(under)[0])
    n_under = np.bincount(pos[under], minlength=len(wc))
    roofed = np.zeros(len(wc), bool)
    roofed[pos[(zb > L + 0.5) & (zb < L + 160)]] = True
    Lw = flat_lev[wc]
    has = last >= 0
    bed = np.where(has, zt[np.maximum(last, 0)], np.nan)
    hi_b = np.where(has, bed - WATER_UNDER, Lw - NO_BED_DEPTH)
    lo_b = np.where(has & (n_under > 1), zb[np.maximum(last, 0)] + 1, -np.inf)
    hi_b[span | (has & (bed >= Lw - 1))] = np.nan      # a solid through the surface, or the bed at it: dry
    nobed = int((~has & ~span).sum())
    ok = ~np.isnan(hi_b)
    roof = np.full(len(wc), np.inf)
    above = zb > L + 0.5
    np.minimum.at(roof, pos[above], zb[above])
    # a body of one level with no cell open to the sky (nothing solid OPEN_SKY over it) is under a building or a
    # deck all over: a flooded interior or a cellar, not water anyone reaches from outside; left dry
    from scipy import ndimage
    flat_ok = np.zeros(nx * ny, np.int8)
    enclosed = np.zeros(len(wc), bool)
    n_enc = 0
    for lv in np.unique(Lw[ok]):
        sel = ok & (Lw == lv)
        flat_ok[:] = 0
        flat_ok[wc[sel]] = 1
        lab, n = ndimage.label(flat_ok.reshape(ny, nx))
        ids = lab.ravel()[wc[sel]]
        opened = np.zeros(n + 1, bool)
        opened[ids[roof[sel] - lv >= OPEN_SKY]] = True
        e = ~opened[ids]
        enclosed[np.nonzero(sel)[0][e]] = True
        n_enc += int((~opened[1:]).sum())
    report['water_enclosed_bodies'] = n_enc
    report['water_enclosed_m2'] = round(float(enclosed.sum()) * CELL * CELL / UPM ** 2)
    hi_b[enclosed] = np.nan
    ok = ~np.isnan(hi_b)
    report['water_cells_wet'] = int(ok.sum())
    report['water_cells_no_bed'] = nobed
    report['water_cells_roofed_160'] = int((roofed & ok).sum())
    if debug is not None:       # every wet cell: centre, level, bed (NaN: none), water bottom, the solid over it
        cj, ci = np.divmod(wc[ok], nx)
        Path(debug).parent.mkdir(parents=True, exist_ok=True)
        np.savez_compressed(debug, x=lo[0] + (ci + 0.5) * CELL, y=lo[1] + (cj + 0.5) * CELL, level=Lw[ok], bed=bed[ok],
                            bottom=hi_b[ok], floor_under=lo_b[ok], roof=roof[ok])
    # boxes: per level, row runs whose [max lo_b, min hi_b] stays open, then runs stacked over rows with the same span
    H = np.full(nx * ny, np.nan)
    Lo = np.full(nx * ny, -np.inf)
    H[wc[ok]] = hi_b[ok]
    Lo[wc[ok]] = lo_b[ok]
    H, Lo, LV = H.reshape(ny, nx), Lo.reshape(ny, nx), flat_lev.reshape(ny, nx)
    boxes = []
    for L in np.unique(LV[~np.isnan(H)]):
        m = (LV == L) & ~np.isnan(H)
        open_runs = {}
        for j in range(ny):
            row = np.nonzero(m[j])[0]
            runs = []
            k = 0
            while k < len(row):
                i0 = row[k]
                h, l = H[j, i0], Lo[j, i0]
                i1 = i0
                while k + 1 < len(row) and row[k + 1] == i1 + 1 and min(h, H[j, i1 + 1]) > max(l, Lo[j, i1 + 1]) + 1 \
                        and i1 - i0 < 255:
                    k += 1
                    i1 += 1
                    h, l = min(h, H[j, i1]), max(l, Lo[j, i1])
                runs.append((i0, i1, h, l))
                k += 1
            nxt = {}
            for i0, i1, h, l in runs:
                prev = open_runs.pop((i0, i1), None)
                if prev is not None and min(prev[1], h) > max(prev[2], l) + 1 and j - prev[0] < 256:
                    nxt[(i0, i1)] = (prev[0], min(prev[1], h), max(prev[2], l))
                else:
                    if prev is not None:
                        boxes.append((i0, i1, prev[0], j - 1, prev[1], L))
                    nxt[(i0, i1)] = (j, h, l)
            for (i0, i1), (j0, h, l) in open_runs.items():
                boxes.append((i0, i1, j0, j - 1, h, L))
            open_runs = nxt
        for (i0, i1), (j0, h, l) in open_runs.items():
            boxes.append((i0, i1, j0, ny - 1, h, L))
    out = []
    for i0, i1, j0, j1, h, L in boxes:
        out.append((np.array([lo[0] + i0 * CELL, lo[1] + j0 * CELL, np.floor(h)]),
                    np.array([lo[0] + (i1 + 1) * CELL, lo[1] + (j1 + 1) * CELL, round(float(L), 3)])))
    report['water_boxes'] = len(out)
    return out


def brush_bounds_one(p, i):
    """a rewritten brush i's bounds from its first six (new) sides"""
    f = int(p.brushes[i]['first_side']) - len(p.sides)
    d = [float(p.new_planes[p.new_sides[f + k][0] - len(p.planes)][1]) for k in range(6)]
    return np.array([-d[0], -d[2], -d[4]]), np.array([d[1], d[3], d[5]])


def brush_bounds(p):
    """(mn, mx, first side, side count, player-solid) of every brush, bounds from the first six sides"""
    br = p.brushes
    fs = br['first_side'].astype(np.int64)
    ok = br['num_sides'] >= 6
    d = np.stack([p.planes['dist'][p.sides['plane'][np.where(ok, fs + k, 0)]] for k in range(6)], 1).astype(np.float64)
    mn = np.stack([-d[:, 0], -d[:, 2], -d[:, 4]], 1)
    mx = np.stack([d[:, 1], d[:, 3], d[:, 5]], 1)
    flags = p.shaders['content_flags'].astype(np.int64)
    is_sky = np.array([b'sky' in bytes(n).lower() for n in p.shaders['name']])
    solid = ok & ((flags[br['shader']] & (CONTENTS_SOLID | CONTENTS_PLAYERCLIP)) != 0) & ~is_sky[br['shader']]
    return mn, mx, fs, br['num_sides'].astype(np.int64), solid


def leaves_for(nodes, planes, lo, hi, pad=1.0):
    """leaf indices the box [lo, hi] (+-pad) reaches walking the node planes"""
    out, stack = [], [0]
    while stack:
        n = stack.pop()
        if n < 0:
            out.append(-n - 1)
            continue
        nd = nodes[n]
        pl = planes[nd['plane']]
        nrm, d = pl['normal'].astype(np.float64), float(pl['dist'])
        far = np.where(nrm > 0, hi, lo) @ nrm
        near = np.where(nrm > 0, lo, hi) @ nrm
        if far >= d - pad:
            stack.append(int(nd['children'][0]))
        if near <= d + pad:
            stack.append(int(nd['children'][1]))
    return out


# ------------------------------------------------------------------------------------------------ steep faces

def steep_brushes(p, shapes_json, names, origin, report):
    """Brushes whose bounds match a convex shape named by the regex: {brush: shape name}"""
    d = json.loads(Path(shapes_json).read_text(encoding='utf-8'))
    rx = re.compile(names, re.I)
    sel = [s for s in d['shapes'] if s.get('kind') == 'convex' and rx.search(s['name']) and s['verts']]
    mn, mx, *_ = brush_bounds(p)
    order = np.argsort(mn[:, 0], kind='stable')
    xs = mn[order, 0]
    found, missing = {}, 0
    for s in sel:
        v = (np.array(s['verts']) - origin) * UPM
        want = np.r_[v.min(0), v.max(0)]
        c = order[np.searchsorted(xs, want[0] - 1.0):np.searchsorted(xs, want[0] + 1.0)]
        c = c[np.abs(np.c_[mn[c], mx[c]] - want).max(1) <= 1.0]
        if not len(c):
            missing += 1
        else:
            found[int(c[0])] = s['name']
    report['steep_shapes'] = len(sel)
    report['steep_shapes_unmatched'] = missing
    return found


def clip_steep(p, i, report):
    """Clip brush i's steep up-facing sides by planes hinged on their lowest edge at normal z STEEP_TO; rewrite its
    sides (bevels rebuilt). -> the number of faces clipped"""
    N, D, S = p.brush_planes(i)
    real = S != p.bevel
    N, D, S = N[real], D[real], S[real]
    polys = polygons(N, D)

    def area(q):
        return 0.5 * np.linalg.norm(np.cross(q - q[0], np.roll(q, -1, 0) - q[0]).sum(0)) if q is not None else 0.0
    # the hull's downhill: its walkable faces' horizontal normal, area-weighted (a ramp's faces lean downhill)
    down = np.zeros(2)
    for n, q in zip(N, polys):
        if n[2] >= STEEP[1] and q is not None and len(q) >= 3:
            down += n[:2] * area(q)
    dl = np.linalg.norm(down)
    if dl < 1e-6:
        return 0
    down /= dl
    adds = []
    for k in range(len(N)):         # every steep face once, from the hull as built (a cut never makes the next)
        pk = polys[k]
        if pk is None or len(pk) < 3 or not STEEP[0] < N[k][2] < STEEP[1]:
            continue
        if pk[:, 2].max() - pk[:, 2].min() < 1.0 or area(pk) < 4.0:
            continue
        h = N[k][:2] / np.linalg.norm(N[k][:2])
        if h @ down < STEEP_FACING:        # the hull's sides and back: not walked onto from below
            continue
        m = len(pk)
        ez = [(pk[j, 2] + pk[(j + 1) % m, 2]) / 2 for j in range(m)]
        for j in np.argsort(ez):
            a, b = pk[j], pk[(j + 1) % m]
            if np.linalg.norm(b - a) >= 2.0:
                break
        else:
            continue
        e = (b - a) / np.linalg.norm(b - a)
        if abs(e[2]) > 0.3:
            continue
        nF = N[k]
        w = np.cross(e, nF)
        A, Bz = nF[2], w[2]
        R = np.hypot(A, Bz)
        if R < STEEP_TO:
            continue
        phi = np.arctan2(Bz, A)
        top = pk[np.argmax(pk[:, 2])]
        best = None
        for th in (phi + np.arccos(STEEP_TO / R), phi - np.arccos(STEEP_TO / R)):
            n = np.cos(th) * nF + np.sin(th) * w
            n /= np.linalg.norm(n)
            d = float(n @ a)
            # the walkable plane leans the face's way (its horizontal part with the face's) and cuts the face's top
            if n[:2] @ nF[:2] > 0 and n @ top - d > 0.5 and (best is None or abs(th) < abs(best[2])):
                best = (n, d, th)
        if best is not None:
            adds.append((best[0], best[1], S[k]))
    clipped = len(adds)
    if clipped:
        N2 = np.vstack([N] + [n[None] for n, _, _ in adds])
        D2 = np.r_[D, [d for _, d, _ in adds]]
        S2 = np.r_[S, [sh for _, _, sh in adds]]
        old = np.concatenate([q for q in polys if q is not None and len(q) >= 3])
        newp = [q for q in polygons(N2, D2) if q is not None and len(q) >= 3]
        new = np.concatenate(newp) if newp else None
        # a cut keeps the hull's top and most of its plan (else it is not a front lip: left as built)
        if new is None or new[:, 2].max() < old[:, 2].max() - 1.0 or                 np.prod(np.ptp(new[:, :2], 0)) < 0.6 * np.prod(np.ptp(old[:, :2], 0)):
            report['steep_refused'] = report.get('steep_refused', 0) + 1
            return 0
        N, D, S = N2, D2, S2
    if not clipped:
        return 0
    sides = rebevel(N, D, S, p.bevel)
    first, cnt = p.add_sides(sides)
    p.brushes[i]['first_side'], p.brushes[i]['num_sides'] = first, cnt
    return clipped


# ------------------------------------------------------------------------------------------------ main

def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('src', type=Path)
    ap.add_argument('dst', type=Path)
    ap.add_argument('--water', help='the scene pack (materials.json beside it)')
    ap.add_argument('--box', type=float, nargs=4)
    ap.add_argument('--steep-shapes', type=Path)
    ap.add_argument('--steep-names', default='stair')
    ap.add_argument('--origin', type=float, nargs=3, default=(0.0, 0.0, 0.0), help="the build's origin, game metres")
    ap.add_argument('--water-shader', default='textures/levelport/water_volume')
    ap.add_argument('--report', type=Path)
    ap.add_argument('--debug', type=Path, help='an npz of the wet cells (centre, level, bed, bottom, roof)')
    a = ap.parse_args(argv)
    t0 = time.time()
    report = {'src': str(a.src)}
    with zipfile.ZipFile(a.src) as z:
        name = next(n for n in z.namelist() if n.lower().endswith('.bsp'))
        data = z.read(name)
    report['src_bsp_sha256'] = hashlib.sha256(data).hexdigest()
    b = colbsp.Rbsp(bytearray(data))
    del data
    p = Patch(b)
    replace = {}
    # (water first: its beds and the steep hulls' matching read the brushes as built)
    if a.water:
        box = a.box
        if box is None:
            mn, mx, fs, ns, solid = brush_bounds(p)
            clip = (p.shaders['content_flags'][p.brushes['shader']] & CONTENTS_PLAYERCLIP) != 0
            box = [float(mn[clip, 0].min()), float(mn[clip, 1].min()), float(mx[clip, 0].max()), float(mx[clip, 1].max())]
        report['water_box'] = box
        T = scene_water(a.water)
        boxes = water_boxes(p, T, box, report, a.debug)
        sh = p.shader(a.water_shader, MATERIAL_WATER, CONTENTS_WATER | CONTENTS_TRANSLUCENT)
        nodes, leafs = b.lump(L_NODES, NODE), b.lump(L_LEAFS, LEAF).copy()
        lb = b.lump(L_LEAFBRUSHES, np.dtype('<i4'))
        add = {}
        first_new = len(p.brushes)
        for k, (lo, hi) in enumerate(boxes):
            f, c = p.add_sides(axial_box_sides(lo, hi, sh))
            p.new_brushes.append((f, c, sh))
            for leaf in leaves_for(nodes, p.planes, lo, hi):
                add.setdefault(leaf, []).append(first_new + k)
        extra = [lb]
        at = len(lb)
        for leaf, ids in sorted(add.items()):
            old = lb[leafs[leaf]['first_brush']:leafs[leaf]['first_brush'] + leafs[leaf]['num_brushes']]
            extra.append(np.r_[old, ids].astype(np.int32))
            leafs[leaf]['first_brush'], leafs[leaf]['num_brushes'] = at, len(old) + len(ids)
            at += len(old) + len(ids)
        replace[L_LEAFBRUSHES] = np.concatenate(extra)
        replace[L_LEAFS] = leafs
        report['water_leaves_touched'] = len(add)
        report['water_volume_m3'] = round(sum(float(np.prod(hi - lo)) for lo, hi in boxes) / UPM ** 3)
        print('water: %d boxes in %d leaves' % (len(boxes), len(add)), flush=True)
    if a.steep_shapes:
        found = steep_brushes(p, a.steep_shapes, a.steep_names, np.array(a.origin), report)
        n_faces = n_brushes = 0
        per = {}
        for i, nm in sorted(found.items()):
            c = clip_steep(p, i, report)
            if c:
                n_brushes += 1
                n_faces += c
                mn_, mx_ = brush_bounds_one(p, i)
                report.setdefault('steep_clipped', []).append([nm, [round(float(v)) for v in (mn_ + mx_) / 2]])
                per[nm.rsplit('.', 1)[0]] = per.get(nm.rsplit('.', 1)[0], 0) + 1
        report['steep_brushes_matched'] = len(found)
        report['steep_brushes_clipped'] = n_brushes
        report['steep_faces_clipped'] = n_faces
        report['steep_by_shape'] = per
        print('steep: %d hulls matched, %d clipped (%d faces)' % (len(found), n_brushes, n_faces), flush=True)
    replace.update(p.lumps())
    model = b.lump(L_MODELS, MODEL).copy()
    model[0]['num_brushes'] = len(replace[L_BRUSHES]) - model[0]['first_brush'] if len(model) == 1 else \
        model[0]['num_brushes']
    replace[L_MODELS] = model
    out = colbsp.to_bytes(b, replace)
    report['dst_bsp_sha256'] = hashlib.sha256(out).hexdigest()
    report['dst_bsp_bytes'] = len(out)
    a.dst.parent.mkdir(parents=True, exist_ok=True)
    import pk3write
    with zipfile.ZipFile(a.src) as zi, pk3write.writing(a.dst, compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zo:
        for info in zi.infolist():
            if info.filename == name:
                info.compress_type = zipfile.ZIP_DEFLATED
                info.file_size = len(out)
                with zo.open(info, 'w') as g:
                    mv = memoryview(out)
                    for o in range(0, len(mv), 1 << 24):
                        g.write(mv[o:o + (1 << 24)])
            else:
                with zi.open(info) as f, zo.open(info, 'w') as g:
                    shutil.copyfileobj(f, g, 1 << 22)
    h = hashlib.sha256()
    with open(a.dst, 'rb') as f:
        for blk in iter(lambda: f.read(1 << 24), b''):
            h.update(blk)
    report['dst_pk3_sha256'] = h.hexdigest()
    report['seconds'] = round(time.time() - t0, 1)
    if a.report:
        a.report.write_text(json.dumps(report, indent=1), encoding='utf-8')
    print(json.dumps({k: v for k, v in report.items() if k != 'water_roofed_cells'}, indent=1))


if __name__ == '__main__':
    main()
