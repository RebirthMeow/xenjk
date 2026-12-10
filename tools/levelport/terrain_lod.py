"""terrain_lod.py -- coarser LODs for a built scene's terrain chunks, by screen-space error, as an overlay .xscn.

  python -I terrain_lod.py <scene .pk3 holding maps/<map>.xscn> <out .pk3> [--map w3_city] [--px 1] [--cell-px 12]

The W3 terrain (w3scene.py: 64-cell chunks of the tiles' grids, flag 0x1000) has one LOD, so far ground draws every
1 m cell: from Beauclair's skyline view 2.7 M terrain triangles at about 1.7 fragments each, 9.8 of 17.2 GPU ms at 4K,
still 8.2 at 1080p (.codex-research/perf4k-20261210). This adds, to every chunk that is a whole regular grid (no hole
cuts, no split or stitched cells), LODs at every 2nd, 4th, 8th and 16th vertex that share the chunk's own vertices:
- **No cracks.** A coarse LOD keeps every vertex of the chunk's border; the coarse cells along the border are fans
  from their centre over the border's full vertices. Any LOD meets any neighbour's LOD (and the far ring's stitching,
  the hole-cut chunks) edge for edge.
- **No new vertices.** The .xw3b vertex stream and every other file stay as they are; only the indices, parts, LODs
  and the terrain meshes' LOD ranges change.
- **Switch distances.** LOD k (step s) replaces the one before once both its height error (the --pct percentile of
  how far the full grid's vertices lie off the coarse surface) projects under --px pixels and its coarse cell under --cell-px pixels, at 2160
  pixels of view height and r_sceneLodBias 1 (Play_Beauclair's bias 2 halves both). r_sceneLodFade crossfades.

Reads the scene from a pack (the installed overlay wins: zz_<map>_scene_banquet.pk3) and writes a pack holding only
the new maps/<map>.xscn, stored (scene files must be stored: FS_RangeOpen). Name it to sort after the pack it
overrides (zz_<map>_scene_tlod.pk3: 't' after 'b')."""
import argparse
import struct
import sys
import zipfile
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from xscn import SCENE_VERT, xscn_head_of, xscn_rebuild  # noqa: E402

MESH = np.dtype([('c', '<f4', 3), ('r', '<f4'), ('first', '<u4'), ('num', '<u4'), ('pad', '<u4', 2)])
LOD = np.dtype([('first', '<u4'), ('num', '<u4'), ('screen', '<f4'), ('pad', '<u4')])
PART = np.dtype([('fi', '<u4'), ('ni', '<u4'), ('vo', '<i4'), ('mi', '<u4')])
VIEW_H = 2160.0
STEPS = (2, 4, 8, 16)


def coarse(n, s):
    """Triangles (local grid indices, row-major (n+1) x (n+1)) of an n x n chunk at every s-th vertex, the border kept
    whole: inner cells two triangles on the (i, j)-(i+s, j+s) diagonal as the full grid's, border cells fans from
    their centre over their sides (a side on the border with all its vertices), counter-clockwise as w3tmesh's"""
    m = n + 1
    k = lambda i, j: i * m + j  # noqa: E731
    tris = []
    for I in range(0, n, s):
        for J in range(0, n, s):
            if 0 < I and I + s < n and 0 < J and J + s < n:
                tris += [(k(I, J), k(I, J + s), k(I + s, J + s)), (k(I, J), k(I + s, J + s), k(I + s, J))]
                continue
            ring = []
            ring += [k(I, j) for j in (range(J, J + s) if I == 0 else (J,))]
            ring += [k(i, J + s) for i in (range(I, I + s) if J + s == n else (I,))]
            ring += [k(I + s, j) for j in (range(J + s, J, -1) if I + s == n else (J + s,))]
            ring += [k(i, J) for i in (range(I + s, I, -1) if J == 0 else (I + s,))]
            c = k(I + s // 2, J + s // 2)
            tris += [(c, ring[t], ring[(t + 1) % len(ring)]) for t in range(len(ring))]
    return np.array(tris, np.int64)


def height_error(Z, s, q=100.0):
    """How far the full grid's heights lie off the coarse surface at step s: the q-th percentile of the vertices'
    misses (100: the most; the inner cells' two triangles, which bound the border fans' too within the cell)"""
    n = Z.shape[0] - 1
    i = np.arange(n + 1)
    ci = np.minimum(i // s, n // s - 1)
    f = (i - ci * s) / s
    C = Z[::s, ::s]
    a = C[ci][:, ci]
    b = C[ci][:, ci + 1]            # (i, j+s)
    c = C[ci + 1][:, ci + 1]        # (i+s, j+s)
    d = C[ci + 1][:, ci]            # (i+s, j)
    fi, fj = f[:, None], f[None, :]
    up = a + fj * (b - a) + fi * (c - b)        # fj >= fi: (a, b, c)
    lo = a + fi * (d - a) + fj * (c - d)        # fi > fj: (a, c, d)
    return float(np.percentile(np.abs(Z - np.where(fj >= fi, up, lo)), q))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('src', type=Path)
    ap.add_argument('out', type=Path)
    ap.add_argument('--map', default='w3_city')
    ap.add_argument('--px', type=float, default=1.0, help='height error in pixels at a switch (bias 1, 2160 high)')
    ap.add_argument('--cell-px', type=float, default=12.0, help="a coarse cell's size in pixels at a switch")
    ap.add_argument('--pct', type=float, default=99.0, help="the height error's percentile over the chunk's vertices "
                    "(100: the most; 99 lets a wall foot or a cut's edge, a few vertices, not hold the whole chunk)")
    ap.add_argument('--flag', type=lambda v: int(v, 0), default=0x1000, help="the terrain materials' flag")
    a = ap.parse_args()
    if a.out.exists():
        sys.exit('terrain_lod: %s exists' % a.out)
    name = 'maps/%s.xscn' % a.map
    with zipfile.ZipFile(a.src) as z:
        blob = z.read(name)
    _, version, counts, offs = xscn_head_of(blob)
    nsec = len(counts)
    ends = offs[1:] + [len(blob)]
    sec = [blob[offs[k]:ends[k]] for k in range(nsec)]
    V = np.frombuffer(sec[0], SCENE_VERT, counts[0])
    I = np.frombuffer(sec[1], '<u4', counts[1])
    meshes = np.frombuffer(sec[2], MESH, counts[2]).copy()
    lods = np.frombuffer(sec[3], LOD, counts[3])
    parts = np.frombuffer(sec[4], PART, counts[4])
    # material records: 64 B paths then <2I10f (kind, flags, ...): the record size from the section's length
    msize = None
    for npaths in range(1, 32):
        sz = 64 * npaths + 48
        if (sz * counts[5] + 15) & ~15 == len(sec[5]) or sz * counts[5] == len(sec[5]):
            msize = sz
            break
    if msize is None:
        sys.exit('terrain_lod: material records of unknown size (%d B for %d)' % (len(sec[5]), counts[5]))
    mflags = np.array([struct.unpack_from('<I', sec[5], k * msize + msize - 44)[0] for k in range(counts[5])])
    terrain_mats = set(np.flatnonzero(mflags & a.flag).tolist())
    print('terrain_lod: %s v%d: %d vertices, %d indices, %d meshes, %d LODs, %d parts, %d materials (%d B; %d terrain)' % (
        name, version, counts[0], counts[1], counts[2], counts[3], counts[4], counts[5], msize, len(terrain_mats)))

    new_idx, new_parts, new_lods = [], [], []
    ni_at, np_at, nl_at = counts[1], counts[4], counts[3]
    done = skipped = tri_before = tri_after_max = 0
    by_n = {}
    for mi, M in enumerate(meshes):
        if M['num'] != 1:
            continue
        L = lods[M['first']]
        if L['num'] != 1:
            continue
        P = parts[L['first']]
        if int(P['mi']) not in terrain_mats:
            continue
        idx = I[P['fi']:P['fi'] + P['ni']].astype(np.int64)
        base, top = int(idx.min()), int(idx.max())
        nv = top - base + 1
        n = int(round(np.sqrt(nv))) - 1
        if (n + 1) ** 2 != nv or n < 4 or n & (n - 1) or len(idx) != 6 * n * n:
            skipped += 1        # (hole cuts, split or stitched cells: kept as they are)
            continue
        G = V['pos'][P['vo'] + base:P['vo'] + base + nv].astype(np.float64).reshape(n + 1, n + 1, 3)
        dj, di = G[:, 1:] - G[:, :-1], G[1:] - G[:-1]
        if np.abs(dj[..., :2] - dj[0, 0, :2]).max() > 1e-3 or np.abs(di[..., :2] - di[0, 0, :2]).max() > 1e-3:
            skipped += 1
            continue
        cell = float(np.linalg.norm(dj[0, 0, :2]))
        # winding: the full grid's first triangle's facing
        t0 = idx[:3] - base
        e = G.reshape(-1, 3)
        face0 = np.cross(e[t0[1]] - e[t0[0]], e[t0[2]] - e[t0[0]])[2]
        r = float(M['r'])
        Z = G[..., 2]
        levels, prev = [], None
        for s in STEPS:
            if s > n // 2:
                break
            err = height_error(Z, s, a.pct)
            t_err = 2 * a.px * r / (err * VIEW_H) if err > 1e-6 else 0.0
            t_cell = 2 * a.cell_px * r / (s * cell * VIEW_H)
            t = min(t_err, t_cell) if t_err > 0 else t_cell
            if prev is not None:
                t = min(t, prev)
            tri = coarse(n, s)
            f = np.cross(e[tri[0, 1]] - e[tri[0, 0]], e[tri[0, 2]] - e[tri[0, 0]])[2]
            if (f > 0) != (face0 > 0):
                tri = tri[:, ::-1]
            levels.append((t, tri))
            prev = t
        if not levels:
            continue
        # the mesh's LODs: its own first (until the first switch), then each coarser one
        first_lod = nl_at + len(new_lods)
        # (its first LOD's part as a copy: the renderer refuses a part two LOD records name, and the chunk's old record
        # stays, unused)
        new_parts.append((int(P['fi']), int(P['ni']), int(P['vo']), int(P['mi'])))
        new_lods.append((np_at + len(new_parts) - 1, 1, levels[0][0], 0))
        for k, (t, tri) in enumerate(levels):
            fi = ni_at + sum(len(x) for x in new_idx)
            ix = (tri + base).astype('<u4').ravel()
            new_idx.append(ix)
            new_parts.append((fi, len(ix), int(P['vo']), int(P['mi'])))
            nxt = levels[k + 1][0] if k + 1 < len(levels) else 0.0
            new_lods.append((np_at + len(new_parts) - 1, 1, nxt, 0))
        meshes[mi]['first'], meshes[mi]['num'] = first_lod, 1 + len(levels)
        done += 1
        tri_before += 2 * n * n
        tri_after_max += len(levels[-1][1])
        by_n[(n, round(cell, 2))] = by_n.get((n, round(cell, 2)), 0) + 1
    print('terrain_lod: %d terrain chunks given %s LODs (grid sizes %s), %d kept whole; coarsest %d of %d triangles' % (
        done, '+'.join(str(s) for s in STEPS), by_n, skipped, tri_after_max, tri_before))
    if not done:
        sys.exit('terrain_lod: no terrain chunk changed')

    I2 = np.concatenate([np.asarray(I)] + new_idx).astype('<u4')
    P2 = np.concatenate([np.asarray(parts), np.array(new_parts, PART)])
    L2 = np.concatenate([np.asarray(lods), np.array(new_lods, LOD)])
    counts2 = list(counts)
    counts2[1], counts2[2], counts2[3], counts2[4] = len(I2), len(meshes), len(L2), len(P2)
    body = []
    for k in range(nsec):
        b = {1: I2.tobytes(), 2: meshes.tobytes(), 3: L2.tobytes(), 4: P2.tobytes()}.get(k)
        if b is None:
            # (the section's own bytes, without the alignment pad the next offset added)
            b = sec[k]
        body.append((counts2[k], b))
    out = xscn_rebuild(version, body)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    tmp = a.out.with_name(a.out.name + '.partial')
    with zipfile.ZipFile(tmp, 'w', zipfile.ZIP_STORED, allowZip64=True) as z:
        z.writestr(zipfile.ZipInfo(name, (1980, 1, 1, 0, 0, 0)), out, compress_type=zipfile.ZIP_STORED)
    tmp.replace(a.out)
    print('terrain_lod: wrote %s (%d B scene; indices %d -> %d, parts %d -> %d, LODs %d -> %d)' % (
        a.out, len(out), counts[1], len(I2), counts[4], len(P2), counts[3], len(L2)))


if __name__ == '__main__':
    main()
