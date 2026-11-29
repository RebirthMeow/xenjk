"""w3terrain_floors.py <scene.pk3> <work> <out.pk3> [--max 4] [--under 1] [--npz scan.npz]: a Witcher 3 scene's
terrain lowered under the opaque floors laid on it (in a built scene pack; nothing else changes).

The game's terrain often runs a few centimetres over the pavements, quays and stairs placed on it: on the Beauclair
quay (-3590 -40) it stood 0.6-2.2 units over the stone slab and its cobbles showed through the slab in patches. Where
the terrain is 0..--max units (default 4, ~10 cm) over an upward-facing (normal z > 0.7) opaque, non-terrain triangle
of an instance's first LOD, its grid vertex is lowered to --under units (default 1) under that floor: the floor wins
where the two nearly coincide. Terrain further over a floor is left (the designer's ground over a buried mesh).

The lowering is a field on the terrain grid (<work>/terrain tiles: 0.977 m, from -4000 m), and every terrain vertex of
the scene moves by the field interpolated bilinearly in its cell: the grid's own vertices take their value, and the
vertices of a hole's split cells and the far ring's stitched edges follow the same lines as their neighbours (no
cracks). Normals are left (the renderer shades creases from the triangles' planes, fix/w3-terrain-crease).

The scene must be one the work folder built (the terrain grid's positions). Writes every entry stored (the renderer
maps the scene); prints the vertices lowered and the depth histogram."""
import argparse, struct, sys, time, zipfile
from pathlib import Path
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from w3build import terrain_tiles  # noqa: E402

UPM, ORG = 37.5, np.array([-535.0, -1327.5, 0.0])      # game units per metre; the map's origin in W3 metres
GX0, GSTEP = -4000.0, 250.0 / 256                       # the terrain grid: W3 metres of index 0, the step
VD = np.dtype([('pos', '<f4', 3), ('nrm', 'i1', 4), ('tan', 'i1', 4), ('uv', '<f4', 2)])
MD = np.dtype([('c', '<f4', 4), ('fl', '<u4'), ('nl', '<u4'), ('p', '<u4', 2)])
LD = np.dtype([('fp', '<u4'), ('np', '<u4'), ('sc', '<f4'), ('z', '<u4')])
PD = np.dtype([('fi', '<u4'), ('ni', '<u4'), ('vo', '<i4'), ('mi', '<u4')])
MAT = np.dtype([('img', 'S64', 3), ('kind', '<u4'), ('flags', '<u4'), ('rest', 'V40')])


def grid_xy(g):
    """Game units of grid index g (either axis: x with ORG[0], y with ORG[1])"""
    return g * GSTEP + GX0


class Terrain:
    def __init__(self, work):
        self.tiles = {}
        for key, G, props, lat, b in terrain_tiles(work):
            self.tiles[(round(b[0]), round(b[1]))] = ((G - ORG) * UPM, b)

    def z(self, x, y):
        """Bilinear terrain height (game units) at game x, y; nan off the near tiles"""
        mx, my = x / UPM + ORG[0], y / UPM + ORG[1]
        out = np.full(np.shape(x), np.nan)
        kx, ky = np.floor(mx / 250.0) * 250.0, np.floor(my / 250.0) * 250.0
        for k in set(zip(kx.tolist(), ky.tolist())):
            t = self.tiles.get((round(k[0]), round(k[1])))
            if t is None:
                continue
            Q, b = t
            n = Q.shape[0]
            sel = (kx == k[0]) & (ky == k[1])
            fx = (mx[sel] - b[0]) / (b[2] - b[0]) * (n - 1)
            fy = (my[sel] - b[1]) / (b[3] - b[1]) * (n - 1)
            j = np.clip(np.floor(fx).astype(int), 0, n - 2)
            i = np.clip(np.floor(fy).astype(int), 0, n - 2)
            u, v = fx - j, fy - i
            h = Q[..., 2]
            out[sel] = (h[i, j] * (1 - u) * (1 - v) + h[i, j + 1] * u * (1 - v) + h[i + 1, j] * (1 - u) * v
                        + h[i + 1, j + 1] * u * v)
        return out


def read_scene(blob):
    cnt = struct.unpack_from('<10I', blob, 8)
    ofs = struct.unpack_from('<10I', blob, 48)
    S = {'cnt': cnt, 'ofs': ofs}
    S['V'] = np.frombuffer(blob, VD, cnt[0], ofs[0])
    S['I'] = np.frombuffer(blob, '<u4', cnt[1], ofs[1])
    S['meshes'] = np.frombuffer(blob, MD, cnt[2], ofs[2])
    S['lods'] = np.frombuffer(blob, LD, cnt[3], ofs[3])
    S['parts'] = np.frombuffer(blob, PD, cnt[4], ofs[4])
    S['mats'] = np.frombuffer(blob, MAT, cnt[5], ofs[5])
    S['inst'] = np.frombuffer(blob, '<f4', cnt[6] * 16, ofs[6]).reshape(-1, 16)
    S['imesh'] = S['inst'][:, 12].view(np.uint32)
    return S


def lod0_parts(S, mi):
    L = S['meshes'][mi]
    if L['nl'] == 0:
        return []
    lo = S['lods'][L['fl']]
    return [S['parts'][p] for p in range(lo['fp'], lo['fp'] + lo['np'])]


def scan_floors(S, T, max_over):
    """{(gx, gy): (floor z, terrain z)}: per terrain grid vertex the highest opaque upward floor at or under the
    terrain, within 40 units"""
    mats, inst, V, I = S['mats'], S['inst'], S['V']['pos'], S['I']
    floor_mat = ((S['mats']['flags'] & 0x1000) == 0) & (mats['kind'] == 0)
    M3 = inst[:, :12].reshape(-1, 3, 4)
    mc = S['meshes']['c'][S['imesh']]
    C = np.einsum('nij,nj->ni', M3[:, :, :3], mc[:, :3]) + M3[:, :, 3]
    R = mc[:, 3] * np.linalg.norm(M3[:, :, 0], axis=1)
    tz = T.z(C[:, 0], C[:, 1])
    near = np.isfinite(tz) & (np.abs(C[:, 2] - tz) < R + 40.0)
    by_mesh = {}
    for k in np.nonzero(near)[0]:
        by_mesh.setdefault(int(S['imesh'][k]), []).append(k)
    best = {}
    for mi, ks in by_mesh.items():
        tl = []
        for P in lod0_parts(S, mi):
            if floor_mat[P['mi']]:
                tl.append((I[P['fi']:P['fi'] + P['ni']].astype(np.int64) + P['vo']).reshape(-1, 3))
        if not tl:
            continue
        Tr = np.concatenate(tl)
        P0, P1, P2 = (V[Tr[:, c]].astype(np.float64) for c in range(3))
        for k in ks:
            M = M3[k].astype(np.float64)
            A, B, Cc = (P @ M[:, :3].T + M[:, 3] for P in (P0, P1, P2))
            n = np.cross(B - A, Cc - A)
            ln = np.linalg.norm(n, axis=1)
            up = np.zeros(len(n), bool)
            ok = ln > 1e-9
            up[ok] = np.abs(n[ok, 2] / ln[ok]) > 0.7
            if not up.any():
                continue
            A, B, Cc = A[up], B[up], Cc[up]
            lo = np.minimum(np.minimum(A, B), Cc)
            hi = np.maximum(np.maximum(A, B), Cc)
            g0 = np.ceil((lo[:, :2] / UPM + ORG[:2] - GX0) / GSTEP).astype(np.int64)
            g1 = np.floor((hi[:, :2] / UPM + ORG[:2] - GX0) / GSTEP).astype(np.int64)
            has = np.all(g1 >= g0, axis=1)
            if not has.any():
                continue
            A, B, Cc, g0, g1 = A[has], B[has], Cc[has], g0[has], g1[has]
            span = (g1 - g0 + 1).max(axis=0)
            for dy in range(int(span[1])):
                for dx in range(int(span[0])):
                    gx, gy = g0[:, 0] + dx, g0[:, 1] + dy
                    m = (gx <= g1[:, 0]) & (gy <= g1[:, 1])
                    if not m.any():
                        continue
                    px = (grid_xy(gx[m]) - ORG[0]) * UPM
                    py = (grid_xy(gy[m]) - ORG[1]) * UPM
                    a, b, c = A[m], B[m], Cc[m]
                    d = (b[:, 1] - c[:, 1]) * (a[:, 0] - c[:, 0]) + (c[:, 0] - b[:, 0]) * (a[:, 1] - c[:, 1])
                    w1 = ((b[:, 1] - c[:, 1]) * (px - c[:, 0]) + (c[:, 0] - b[:, 0]) * (py - c[:, 1])) / d
                    w2 = ((c[:, 1] - a[:, 1]) * (px - c[:, 0]) + (a[:, 0] - c[:, 0]) * (py - c[:, 1])) / d
                    w3 = 1 - w1 - w2
                    inside = (w1 >= -1e-6) & (w2 >= -1e-6) & (w3 >= -1e-6)
                    if not inside.any():
                        continue
                    fz = (w1 * a[:, 2] + w2 * b[:, 2] + w3 * c[:, 2])[inside]
                    tzz = T.z(px[inside], py[inside])
                    band = np.isfinite(tzz) & (fz > tzz - 40.0) & (fz <= tzz)
                    for g_1, g_2, f, t in zip(gx[m][inside][band].tolist(), gy[m][inside][band].tolist(),
                                              fz[band].tolist(), tzz[band].tolist()):
                        if (g_1, g_2) not in best or f > best[(g_1, g_2)][0]:
                            best[(g_1, g_2)] = (f, t)
    return best


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('pk3')
    ap.add_argument('work')
    ap.add_argument('out')
    ap.add_argument('--max', type=float, default=4.0, help='lower the terrain where it is at most this many units over a floor')
    ap.add_argument('--under', type=float, default=1.0, help='to this many units under the floor')
    ap.add_argument('--npz', help='write the scan (grid index, floor, terrain, delta) here')
    a = ap.parse_args()
    t0 = time.time()
    zi = zipfile.ZipFile(a.pk3)
    name = [n for n in zi.namelist() if n.endswith('.xscn')]
    assert len(name) == 1, name
    blob = bytearray(zi.read(name[0]))
    S = read_scene(bytes(blob))
    T = Terrain(a.work)
    best = scan_floors(S, T, a.max)
    K = np.array(list(best.keys()), np.int64).reshape(-1, 2)
    F = np.array([v[0] for v in best.values()])
    Tz = np.array([v[1] for v in best.values()])
    over = Tz - F
    take = over <= a.max
    delta = np.where(take, F - a.under - Tz, 0.0)
    print('terrain vertices over a floor (within 40 u): %d; lowered (0..%.1f u over): %d; %.0f s' % (
        len(K), a.max, int(take.sum()), time.time() - t0))
    if a.npz:
        np.savez(a.npz, g=K, floor=F, terrain=Tz, delta=delta)
    field = {(int(g[0]), int(g[1])): float(d) for g, d in zip(K[take], delta[take])}
    # every terrain vertex: the field's bilinear value in its cell (local units: the instance's scale)
    tmat = (S['mats']['flags'] & 0x1000) != 0
    vofs = S['ofs'][0]
    moved, total = 0, 0
    pos = np.frombuffer(blob, VD, S['cnt'][0], vofs)['pos'].copy()
    for k in range(len(S['inst'])):
        mi = int(S['imesh'][k])
        ps = lod0_parts(S, mi)
        if not ps or not all(tmat[P['mi']] for P in ps):
            continue
        idx = np.unique(np.concatenate([S['I'][P['fi']:P['fi'] + P['ni']].astype(np.int64) + P['vo'] for P in ps]))
        M = S['inst'][k, :12].reshape(3, 4).astype(np.float64)
        assert np.allclose(M[:, :3], np.diag(np.diag(M[:, :3]))), 'a terrain instance with a rotation'
        w = pos[idx].astype(np.float64) * np.diag(M[:, :3]) + M[:, 3]
        fx = (w[:, 0] / UPM + ORG[0] - GX0) / GSTEP
        fy = (w[:, 1] / UPM + ORG[1] - GX0) / GSTEP
        jx, jy = np.floor(fx + 1e-6).astype(np.int64), np.floor(fy + 1e-6).astype(np.int64)
        u, v = np.clip(fx - jx, 0, 1), np.clip(fy - jy, 0, 1)
        dz = np.zeros(len(idx))
        for ox, oy, wt in ((0, 0, (1 - u) * (1 - v)), (1, 0, u * (1 - v)), (0, 1, (1 - u) * v), (1, 1, u * v)):
            dz += wt * np.array([field.get((int(x) + ox, int(y) + oy), 0.0) for x, y in zip(jx, jy)])
        total += len(idx)
        ch = dz != 0.0
        if ch.any():
            pos[idx[ch], 2] = (pos[idx[ch], 2] + dz[ch] / M[2, 2]).astype(np.float32)
            moved += int(ch.sum())
    V = np.frombuffer(blob, VD, S['cnt'][0], vofs).copy()
    V['pos'] = pos
    blob[vofs:vofs + V.nbytes] = V.tobytes()
    print('terrain vertices %d, moved %d; %.0f s' % (total, moved, time.time() - t0))
    for lo, hi in ((0, 0.5), (0.5, 1), (1, 2), (2, 4)):
        print('  over the floor by [%.1f, %.1f) u: %d' % (lo, hi, int(((over >= lo) & (over < hi) & take).sum())))
    with zipfile.ZipFile(a.out, 'w', zipfile.ZIP_STORED, allowZip64=True) as zo:
        for info in zi.infolist():
            data = bytes(blob) if info.filename == name[0] else zi.read(info)
            o = zipfile.ZipInfo(info.filename, info.date_time)
            o.compress_type = zipfile.ZIP_STORED
            o.external_attr = info.external_attr
            zo.writestr(o, data)
    print('wrote', a.out, '%.0f s' % (time.time() - t0))


if __name__ == '__main__':
    main()
