"""rt_waterfall_art.py -- the waterfall garden's procedural art (rt_waterfall.py, docs/renderer-raytracing.md 11.17):
tiling PBR texture sets (albedo, height -> normal, roughness, metal) and the geometry kit (swept members, lathes,
rocks, terrain helpers). Everything is generated here from seeded noise: no downloaded assets.

Texture conventions
- Swept members (sweep()): u runs along the member, v across its faces: the four main faces take v 0 .. 0.8 (each a
  different u offset), the chamfers v 0.82 .. 0.98. A member texture (lacquer, planks, granite) keeps its clean surface
  in v < 0.8 and its worn edge (chipped lacquer, rounded wood, chipped stone) in the band above.
- Rock bodies (rock()): u runs round the rock (tiling), v is a zone: 0 .. 0.22 moss, .. 0.34 moss thinning, .. 0.66 dry
  stone, .. 0.72 the waterline (wet, algae), .. 1 wet stone; the rock's vertices pick their v from their height over the
  water and how much they face up, so moss sits on top and the wet band at the waterline on every rock.
"""
import io
import math
import os

import numpy as np
from PIL import Image
from scipy.spatial import cKDTree


# ------------------------------------------------------------------ noise

def _hash(ix, seed):
    """ix: (..., d) int64 lattice coordinates -> uniform [0, 1)"""
    h = np.uint64(seed * 2654435761 & 0xffffffff) + np.zeros(ix.shape[:-1], np.uint64)
    primes = (73856093, 19349663, 83492791, 2147483647)
    for k in range(ix.shape[-1]):
        h ^= (ix[..., k].astype(np.int64) & 0xffffffff).astype(np.uint64) * np.uint64(primes[k])
        h = (h ^ (h >> np.uint64(13))) * np.uint64(0x5bd1e995)
        h &= np.uint64(0xffffffffffff)
        h ^= h >> np.uint64(15)
    return (h & np.uint64(0xffffff)).astype(np.float64) / float(0x1000000)


def lattice(x, seed, period=None):
    """value noise at points x (M, d), smooth interpolation; period: per-axis lattice period (tiling)"""
    x = np.asarray(x, float)
    d = x.shape[-1]
    i0 = np.floor(x).astype(np.int64)
    f = x - i0
    f = f * f * f * (f * (f * 6 - 15) + 10)
    out = np.zeros(x.shape[:-1])
    for c in range(1 << d):
        off = np.array([(c >> k) & 1 for k in range(d)], np.int64)
        ii = i0 + off
        if period is not None:
            ii = np.mod(ii, np.asarray(period, np.int64))
        w = np.ones(x.shape[:-1])
        for k in range(d):
            w = w * (f[..., k] if off[k] else 1 - f[..., k])
        out += w * _hash(ii, seed)
    return out


def fbm_pts(x, seed, octaves=4, gain=0.5, ridged=False):
    """fBm at points (M, d) (frequency 1 at octave 0), ~0..1; ridged: 1 - |2n - 1| per octave"""
    x = np.asarray(x, float)
    acc, amp, tot = 0.0, 1.0, 0.0
    for o in range(octaves):
        n = lattice(x * (2 ** o), seed + 101 * o)
        if ridged:
            n = 1 - np.abs(2 * n - 1)
            n = n * n
        acc = acc + amp * n
        tot += amp
        amp *= gain
    return acc / tot


def tex_fbm(shape, freq, seed, octaves=5, gain=0.5, ridged=False):
    """a tiling fBm image (h, w) at base lattice frequency freq (int or (fy, fx)), normalised to 0..1"""
    h, w = shape
    fy, fx = (freq, freq) if np.isscalar(freq) else freq
    y, x = np.mgrid[0:h, 0:w]
    acc, amp, tot = np.zeros(shape), 1.0, 0.0
    for o in range(octaves):
        py, px = fy * 2 ** o, fx * 2 ** o
        pts = np.dstack([y / h * py, x / w * px])
        n = lattice(pts, seed + 101 * o, period=(py, px))
        if ridged:
            n = 1 - np.abs(2 * n - 1)
            n = n * n
        acc += amp * n
        tot += amp
        amp *= gain
    v = acc / tot
    return (v - v.min()) / max(v.max() - v.min(), 1e-9)


def tex_worley(shape, cells, seed, jitter=0.9, stretch=(1.0, 1.0)):
    """tiling Worley: F1, F2 (in cell units) and the nearest point's id, on an n x n jittered grid (cells (ny, nx))"""
    h, w = shape
    ny, nx = (cells, cells) if np.isscalar(cells) else cells
    rng = np.random.default_rng(seed)
    gy, gx = np.mgrid[0:ny, 0:nx]
    pts = np.c_[(gy.ravel() + 0.5 + (rng.random(ny * nx) - 0.5) * jitter),
                (gx.ravel() + 0.5 + (rng.random(ny * nx) - 0.5) * jitter)]
    ids = np.arange(ny * nx)
    P, I = [], []
    for oy in (-ny, 0, ny):
        for ox in (-nx, 0, nx):
            P.append(pts + (oy, ox))
            I.append(ids)
    P, I = np.concatenate(P), np.concatenate(I)
    sy, sx = stretch
    tree = cKDTree(P * (sy, sx))
    yy, xx = np.mgrid[0:h, 0:w]
    q = np.c_[(yy.ravel() + 0.5) / h * ny * sy, (xx.ravel() + 0.5) / w * nx * sx]
    d, k = tree.query(q, k=2)
    return d[:, 0].reshape(shape), d[:, 1].reshape(shape), I[k[:, 0]].reshape(shape)


def sstep(a, b, x):
    t = np.clip((np.asarray(x, float) - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def lerp(a, b, t):
    t = np.asarray(t, float)
    if np.ndim(t) == 2 and (np.ndim(a) in (1, 3) and np.shape(a)[-1] in (3, 4) or
                            np.ndim(b) in (1, 3) and np.shape(b)[-1] in (3, 4)):
        t = t[..., None]
    return np.asarray(a, float) * (1 - t) + np.asarray(b, float) * t


def png(arr):
    b = io.BytesIO()
    Image.fromarray(np.clip(np.round(arr), 0, 255).astype(np.uint8)).save(b, 'PNG')
    return b.getvalue()


def normal_png(h, strength):
    """an OpenGL-convention normal map from a tiling height field (0..1); strength: height units per texel"""
    dx = (np.roll(h, -1, 1) - np.roll(h, 1, 1)) * 0.5 * strength
    dy = (np.roll(h, -1, 0) - np.roll(h, 1, 0)) * 0.5 * strength
    n = np.dstack([-dx, dy, np.ones_like(h)])
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return png((n + 1) * 127.5)


def orm_png(rough, metal=None):
    r = np.clip(rough, 0.02, 1.0)
    m = np.zeros_like(r) if metal is None else np.clip(metal, 0, 1)
    return png(np.dstack([np.full_like(r, 255.0), r * 255, m * 255]))


class TexSet:
    """a PBR set: albedo (h, w, 3|4 sRGB 0..255 floats), height (0..1) and normal strength, roughness, metal"""
    def __init__(self, albedo, height=None, strength=4.0, rough=None, metal=None):
        self.albedo, self.height, self.strength, self.rough, self.metal = albedo, height, strength, rough, metal


def C(*rgb):
    return np.array(rgb, float)


def ramp(v, cols):
    """v (h, w) 0..1 through a list of colours"""
    cols = np.asarray(cols, float)
    t = np.clip(v, 0, 1) * (len(cols) - 1)
    i = np.clip(np.floor(t).astype(int), 0, len(cols) - 2)
    f = (t - i)[..., None]
    return cols[i] * (1 - f) + cols[i + 1] * f


def vband(shape):
    """v (0 top .. 1 bottom) per pixel"""
    h, w = shape
    return np.repeat(((np.arange(h) + 0.5) / h)[:, None], w, 1)


# ------------------------------------------------------------------ texture sets

def lacquer(size=1024, seed=1):
    """vermilion (shu-iro) lacquer over wood: faint grain through the coat, low grime, a few chips; the worn-edge band
    (v > 0.8) rubbed through to the black undercoat and the wood in patches"""
    S = (size, size)
    v = vband(S)
    base = C(178, 40, 22)
    var = tex_fbm(S, 4, seed)
    grain = tex_fbm(S, (48, 3), seed + 1, 4)
    grime = 0.5 * sstep(0.6, 0.9, tex_fbm(S, (3, 6), seed + 2, 5))
    col = base * (0.9 + 0.16 * var)[..., None]
    col *= (1 - 0.07 * sstep(0.45, 0.8, grain))[..., None]
    col = lerp(col, C(92, 34, 24), 0.45 * grime)
    F1, F2, _ = tex_worley(S, 40, seed + 3)
    chips = (F1 < 0.05) & (tex_fbm(S, 8, seed + 4, 3) > 0.8)
    band = sstep(0.8, 0.83, v)
    wear_n = tex_fbm(S, (6, 24), seed + 5, 5)
    worn = band * sstep(0.55, 0.72, wear_n)            # lacquer rubbed thin
    bare = band * sstep(0.74, 0.84, wear_n)            # through to undercoat / wood
    col = lerp(col, C(206, 86, 54), 0.6 * worn)
    under = lerp(C(26, 20, 18), C(72, 46, 30), sstep(0.5, 0.8, grain))
    col = lerp(col, under, np.maximum(bare, chips * 1.0))
    rough = 0.26 + 0.08 * var + 0.18 * grime + 0.3 * worn + 0.25 * np.maximum(bare, chips)
    height = 0.6 - 0.04 * grain - 0.3 * np.maximum(bare, chips) - 0.1 * worn + 0.02 * var
    return TexSet(col, height, 3.0, rough)


def planks(size=512, seed=11):
    """weathered unpainted cedar deck boards, silvered by the weather: raised grain along u, knots, dark seams in the
    edge band"""
    S = (size, size)
    v = vband(S)
    y, x = np.mgrid[0:size, 0:size] / size
    warp = tex_fbm(S, (2, 2), seed, 3)
    grain = sstep(0.3, 0.75, tex_fbm(S, (40, 2), seed + 1, 4) * 0.7 + 0.3 * warp)
    fine = tex_fbm(S, (96, 2), seed + 2, 3)
    knot_F1, _, _ = tex_worley(S, (3, 4), seed + 3, stretch=(1, 0.5))
    knot = sstep(0.07, 0.02, knot_F1) * (tex_fbm(S, 2, seed + 4, 2) > 0.6)
    silver = tex_fbm(S, (3, 6), seed + 5, 4)
    col = lerp(C(128, 104, 82), C(150, 140, 126), sstep(0.3, 0.8, silver))
    col = col * (0.82 + 0.18 * grain[..., None]) * (0.92 + 0.08 * fine[..., None])
    col = lerp(col, C(62, 44, 32), 0.8 * knot)
    edge = sstep(0.8, 0.84, v)
    col = lerp(col, col * 0.55, edge * (0.6 + 0.4 * fine))
    cracks = sstep(0.93, 0.98, tex_fbm(S, (40, 2), seed + 6, 3)) * (1 - edge)
    col = lerp(col, C(40, 32, 26), 0.8 * cracks)
    rough = 0.7 + 0.12 * silver - 0.1 * grain + 0.1 * edge
    height = 0.55 + 0.12 * grain + 0.05 * fine - 0.4 * cracks - 0.25 * edge - 0.1 * knot
    return TexSet(col, height, 4.0, rough)


def black_iron(size=256, seed=21):
    """black-lacquered iron fittings (kanamono): hammered, a little rust in the pits"""
    S = (size, size)
    F1, F2, _ = tex_worley(S, 14, seed)
    ham = F2 - F1
    n = tex_fbm(S, 6, seed + 1)
    rust = sstep(0.75, 0.9, tex_fbm(S, 5, seed + 2)) * 0.5
    col = lerp(C(20, 20, 22) * (0.85 + 0.3 * n[..., None]), C(70, 44, 30), rust)
    rough = 0.38 + 0.15 * n + 0.3 * rust
    metal = 0.75 - 0.5 * rust
    return TexSet(col, 0.5 + 0.15 * ham + 0.05 * n, 2.0, rough, metal)


def brass(size=512, seed=31):
    """the giboshi's cast bronze-brass: polished highs, darker tarnish, green patina gathering low (lathe v 1 = the
    bottom) and in the hollows"""
    S = (size, size)
    v = vband(S)
    n = tex_fbm(S, 6, seed)
    tarn = tex_fbm(S, 3, seed + 1)
    pat = sstep(0.78, 0.95, tex_fbm(S, 8, seed + 2) + 0.25 * v)
    col = lerp(C(214, 168, 92), C(132, 98, 52), 0.7 * sstep(0.3, 0.8, tarn))
    col = lerp(col, C(96, 140, 116), 0.85 * pat)
    rough = 0.22 + 0.2 * tarn + 0.45 * pat
    metal = 1.0 - 0.9 * pat
    return TexSet(col * (0.95 + 0.1 * n[..., None]), 0.5 + 0.2 * pat + 0.05 * n, 2.0, rough, metal)


def granite(size=512, seed=41, band=True, weather=0.4, tint=(150, 148, 142), fleck=1.0):
    """grey granite (mikage-ishi): black biotite and white feldspar flecks, tool marks; band: chipped edges in v > 0.8;
    weather: lichen and dark streaks"""
    S = (size, size)
    v = vband(S)
    n = tex_fbm(S, 8, seed)
    fl = np.random.default_rng(seed).random(S)
    fleck_n = tex_fbm(S, 64, seed + 1, 2)
    col = C(*tint) * (0.9 + 0.15 * n[..., None])
    col = lerp(col, C(40, 38, 38), fleck * ((fleck_n > 0.78) & (fl > 0.4)))
    col = lerp(col, C(214, 210, 202), fleck * ((fleck_n < 0.2) & (fl > 0.5)))
    tool = 0.5 + 0.5 * np.sin((np.mgrid[0:size, 0:size][1] / size * 60 + 2 * tex_fbm(S, 2, seed + 2, 2)) * 2 * math.pi)
    streak = tex_fbm(S, (2, 24), seed + 3, 4)
    col = lerp(col, col * 0.62, weather * sstep(0.5, 0.85, streak))
    F1, _, _ = tex_worley(S, 18, seed + 4)
    lich = (F1 < 0.32) & (tex_fbm(S, 6, seed + 5, 3) > 0.62)
    col = lerp(col, C(176, 184, 150), weather * 0.8 * lich)
    moss = sstep(0.62, 0.8, tex_fbm(S, 4, seed + 6, 5)) * weather
    col = lerp(col, C(64, 84, 34), 0.8 * moss)
    rough = 0.72 + 0.1 * n + 0.15 * moss
    height = 0.5 + 0.06 * n + 0.04 * tool - 0.1 * lich * 0 + 0.08 * moss
    if band:
        b = sstep(0.8, 0.83, v)
        chip = b * sstep(0.45, 0.7, tex_fbm(S, (6, 20), seed + 7, 4))
        col = lerp(col, col * 0.8 + 18, chip)
        height = height - 0.3 * chip
        rough = rough + 0.08 * chip
    return TexSet(col, height, 3.0, rough)


def rock_zones(size=1024, seed=51, tint=(104, 100, 94), moss_col=((44, 62, 22), (70, 90, 30), (98, 112, 42)),
               lichen=0.5):
    """a rock body's zone texture (v: moss cap, thinning moss, dry stone, the waterline, wet stone; u tiles)"""
    S = (size, size)
    v = vband(S)
    n = tex_fbm(S, 6, seed, 6)
    lo = tex_fbm(S, 2, seed + 1, 3)
    F1, F2, _ = tex_worley(S, 10, seed + 2)
    crack = sstep(0.035, 0.0, F2 - F1) * sstep(0.5, 0.65, tex_fbm(S, 5, seed + 12, 4))
    F1b, F2b, _ = tex_worley(S, 28, seed + 3)
    crack2 = sstep(0.03, 0.0, F2b - F1b) * sstep(0.6, 0.75, tex_fbm(S, 4, seed + 4, 3))
    strata = 0.5 + 0.5 * np.sin((v * 22 + 1.5 * lo) * 2 * math.pi)
    stone = C(*tint) * (0.72 + 0.4 * n[..., None]) * (0.9 + 0.12 * strata[..., None])
    stone = lerp(stone, stone * 0.85 + C(14, 8, 0), sstep(0.4, 0.8, lo))           # warm patches
    stone = lerp(stone, C(36, 34, 30), 0.65 * np.maximum(crack, crack2 * 0.7))
    L1, _, _ = tex_worley(S, 24, seed + 5)
    lich = (L1 < 0.3) & (tex_fbm(S, 8, seed + 6, 3) > 0.6)
    stone = lerp(stone, C(172, 178, 150), lichen * 0.75 * lich)
    mossn = tex_fbm(S, 16, seed + 7, 5)
    moss = ramp(mossn, moss_col) * (0.85 + 0.3 * tex_fbm(S, 64, seed + 8, 2)[..., None])
    # moss cover: full at the top, thinning by noise to 0.34
    cover = sstep(0.36, 0.16, v + 0.12 * (tex_fbm(S, 5, seed + 9, 4) - 0.5))
    cover = np.maximum(cover, sstep(0.6, 0.75, tex_fbm(S, 6, seed + 10, 4)) * sstep(0.6, 0.4, v) * 0.9)
    col = lerp(stone, moss, cover)
    # the waterline: algae, then wet stone
    wet = sstep(0.66, 0.72, v + 0.02 * (n - 0.5))
    algae = sstep(0.65, 0.69, v) * sstep(0.78, 0.7, v)
    col = lerp(col, col * 0.42 + C(4, 8, 4), wet)
    col = lerp(col, C(42, 50, 24), 0.55 * algae)
    rough = lerp(0.78 + 0.1 * n, 0.95, cover)
    rough = lerp(rough, 0.22 + 0.1 * n, wet)
    height = 0.5 + 0.12 * n + 0.05 * strata - 0.35 * np.maximum(crack, crack2 * 0.6)
    height = lerp(height, 0.62 + 0.2 * tex_fbm(S, 40, seed + 11, 3), cover)
    t = TexSet(col, height, 6.0, rough)
    t.masks = dict(cover=cover, wet=wet, algae=algae, moss=moss, n=n)     # (rt_waterfall_scans: a scan's stone in the zones)
    return t


def step_zones(size=1024, seed=61):
    """a stepping stone's zone texture: a worn pale flat top (v < 0.3), rock sides, a moss and algae ring, wet base"""
    S = (size, size)
    v = vband(S)
    r = rock_zones(size, seed, tint=(118, 114, 106), lichen=0.3)
    n = tex_fbm(S, 8, seed + 20)
    top = C(160, 156, 146) * (0.86 + 0.2 * n[..., None])
    fl = tex_fbm(S, 64, seed + 21, 2)
    top = np.where((fl > 0.8)[..., None], top * 0.55, top)
    t = sstep(0.32, 0.26, v)
    col = lerp(r.albedo, top, t)
    ring = sstep(0.55, 0.62, v) * sstep(0.7, 0.64, v) * sstep(0.45, 0.6, tex_fbm(S, 10, seed + 22, 4))
    col = lerp(col, C(58, 78, 28), 0.8 * ring)
    rough = lerp(r.rough, 0.62 + 0.1 * n, t)
    height = lerp(r.height, 0.55 + 0.04 * n, t)
    out = TexSet(col, height, 5.0, rough)
    out.masks = dict(r.masks, ring=ring, top=t)
    return out


def moss(size=512, seed=71, cols=((40, 58, 20), (62, 84, 28), (92, 108, 40), (70, 74, 36)), soil=0.0, leaves=0.0):
    """cushion moss (tiling): domed cushions, bright tips, soil showing through (soil), fallen maple flecks (leaves)"""
    S = (size, size)
    F1, F2, _ = tex_worley(S, 44, seed)
    dome = np.clip(1 - F1 / 0.75, 0, 1)
    n = tex_fbm(S, 8, seed + 1, 6)
    fine = tex_fbm(S, 96, seed + 2, 2)
    col = ramp(0.75 * n + 0.25 * dome, cols) * (0.8 + 0.35 * fine[..., None])
    col = lerp(col, col * 0.7, sstep(0.2, 0.0, dome))
    rough = 0.9 + 0.06 * fine
    height = 0.4 * dome + 0.15 * n + 0.08 * fine
    if soil:
        s = sstep(0.62, 0.76, tex_fbm(S, 5, seed + 3, 5)) * soil
        col = lerp(col, C(70, 56, 42) * (0.8 + 0.3 * fine[..., None]), s)
        height = height - 0.2 * s
    if leaves:
        L1, _, Lid = tex_worley(S, 30, seed + 4)
        pick = (np.random.default_rng(seed).random(Lid.max() + 1) < leaves)[Lid]
        leaf = pick & (L1 < 0.18)
        lc = np.random.default_rng(seed + 1).random((Lid.max() + 1, 1))
        lcol = lerp(C(168, 36, 18), C(214, 110, 30), lc[Lid][..., 0])
        col = np.where(leaf[..., None], lcol, col)
        rough = np.where(leaf, 0.7, rough)
    return TexSet(col, height, 5.0, rough)


def pebbles(size=512, seed=81, wet=1.0, silt=0.0):
    """rounded pebbles (Worley domes) in greys and browns; wet: darker and glossy; silt: the pond bed's mud between"""
    S = (size, size)
    F1, F2, cid = tex_worley(S, 18, seed, jitter=1.0)
    rng = np.random.default_rng(seed)
    pc = rng.random((cid.max() + 1, 3))
    tone = lerp(C(80, 78, 74), C(150, 140, 124), pc[cid][..., 0])
    tone = lerp(tone, C(110, 92, 70), 0.5 * (pc[cid][..., 1] > 0.7))
    edge = F2 - F1
    dome = np.clip(edge / 0.35, 0, 1) ** 0.5
    n = tex_fbm(S, 16, seed + 1, 4)
    col = tone * (0.75 + 0.3 * dome[..., None]) * (0.9 + 0.15 * n[..., None])
    gap = sstep(0.12, 0.03, edge)
    col = lerp(col, C(52, 46, 38), gap)
    if silt:
        s = sstep(0.4, 0.7, tex_fbm(S, 4, seed + 2, 5)) * silt
        col = lerp(col, C(58, 56, 42) * (0.85 + 0.3 * n[..., None]), s)
        col = lerp(col, col * 0.8 + C(0, 10, 2), 0.5)      # algae film
    col = lerp(col, col * 0.55, wet)
    rough = lerp(0.75 + 0.1 * n, 0.28 + 0.12 * gap + 0.1 * n, wet)
    height = 0.3 + 0.6 * dome - 0.2 * gap
    return TexSet(col, height, 6.0, rough)


def cliff(size=1024, seed=91, wet=0.0):
    """the cliff's layered stone (world-planar: u along x, v down): strata ledges, vertical joints, dark water streaks,
    moss on the ledges; wet: the face beside the fall, darker, glossy, algae"""
    S = (size, size)
    v = vband(S)
    warp = tex_fbm(S, 2, seed, 3)
    n = tex_fbm(S, 6, seed + 1, 6)
    layer = (v * 5 + 0.6 * warp) % 1.0
    ledge = sstep(0.82, 0.9, layer) * sstep(1.0, 0.94, layer)
    band = tex_fbm(S, (5, 1), seed + 2, 3)
    col = ramp(0.5 * band + 0.5 * n, [(82, 78, 72), (112, 106, 96), (138, 128, 112), (98, 96, 90)])
    F1, F2, _ = tex_worley(S, (4, 9), seed + 3, stretch=(0.35, 1.0))
    joint = sstep(0.04, 0.0, F2 - F1) * sstep(0.45, 0.6, tex_fbm(S, 4, seed + 7, 3))
    col = lerp(col, C(34, 32, 30), 0.7 * joint)
    col = lerp(col, C(52, 48, 42), 0.45 * ledge)
    streak = sstep(0.6, 0.85, tex_fbm(S, (2, 14), seed + 4, 5))
    col = lerp(col, col * 0.62, 0.4 * streak)
    mossy = sstep(0.62, 0.8, tex_fbm(S, 8, seed + 5, 5)) * sstep(0.55, 0.85, layer + 0.3 * tex_fbm(S, 6, seed + 8, 3))
    col = lerp(col, C(58, 78, 30) * (0.85 + 0.3 * n[..., None]), 0.85 * mossy)
    rough = 0.82 + 0.08 * n + 0.05 * mossy
    height = 0.5 + 0.18 * n - 0.25 * ledge - 0.3 * joint + 0.1 * (layer < 0.8) + 0.1 * mossy
    if wet:
        col = lerp(col, col * 0.4 + C(6, 12, 8), wet)
        rough = lerp(rough, 0.2 + 0.1 * n, wet)
    return TexSet(col, height, 6.0, rough)


def bark(size=512, seed=101, kind='maple'):
    """bark (u round, v along): maple smooth grey-brown with faint streaks; pine deep plates and fissures"""
    S = (size, size)
    n = tex_fbm(S, 6, seed, 5)
    if kind == 'maple':
        st = tex_fbm(S, (2, 24), seed + 1, 4)
        col = ramp(0.6 * st + 0.4 * n, [(70, 64, 54), (100, 94, 80), (118, 112, 98)])
        lent = sstep(0.85, 0.95, tex_fbm(S, (64, 8), seed + 2, 2))
        col = lerp(col, C(60, 50, 40), 0.5 * lent)
        return TexSet(col, 0.5 + 0.15 * st + 0.05 * n, 3.0, 0.8 + 0.1 * n)
    F1, F2, _ = tex_worley(S, (5, 14), seed + 3, stretch=(0.3, 1.0))
    fis = sstep(0.15, 0.0, F2 - F1)
    col = ramp(n, [(58, 46, 38), (88, 72, 58), (108, 90, 72)])
    col = lerp(col, C(24, 20, 18), 0.85 * fis)
    return TexSet(col, 0.6 - 0.5 * fis + 0.1 * n, 8.0, 0.88 + 0.08 * n)


def _stamp(rgba, mask, col):
    rgba[mask, :3] = np.clip(col if np.ndim(col) == 1 else col[mask], 0, 255)
    rgba[mask, 3] = 255


def maple_card(size=512, seed=111, palette=((176, 30, 16), (204, 52, 20), (224, 96, 28), (150, 22, 18), (236, 140, 40))):
    """a cluster of palmate (seven-lobed) maple leaves with stalks, on clear; later leaves lighter (depth)"""
    rng = np.random.default_rng(seed)
    yy, xx = np.mgrid[0:size, 0:size] + 0.5
    rgba = np.zeros((size, size, 4))
    n = 110
    for k in range(n):
        rr, aa = size * 0.4 * math.sqrt(rng.random()), rng.uniform(0, 2 * math.pi)
        cx, cy = size / 2 + rr * math.cos(aa), size / 2 + rr * math.sin(aa)
        r = rng.uniform(0.05, 0.085) * size
        rot = rng.uniform(0, 2 * math.pi)
        dx, dy = xx - cx, yy - cy
        a = np.arctan2(dy, dx) - rot
        d = np.hypot(dx, dy)
        lobes = 0.42 + 0.58 * np.abs(np.cos(3.5 * a)) ** 1.6
        back = sstep(0.6, 1.0, np.abs(((a + math.pi) % (2 * math.pi)) - math.pi) / math.pi)   # the notch at the stalk
        inside = d < r * lobes * (1 - 0.45 * back)
        stalk = (np.abs((dx * np.cos(rot + math.pi) + dy * np.sin(rot + math.pi))) < r * 0.9) & \
                (np.abs(-dx * np.sin(rot + math.pi) + dy * np.cos(rot + math.pi)) < 1.2) & \
                ((dx * np.cos(rot + math.pi) + dy * np.sin(rot + math.pi)) > 0)
        base = C(*palette[rng.integers(len(palette))]) * rng.uniform(0.85, 1.1)
        depth = 0.62 + 0.38 * k / n
        vein = np.abs(np.sin(3.5 * a)) < 0.08
        col = np.zeros((size, size, 3)) + base * depth
        col[vein] *= 0.8
        col *= (0.85 + 0.15 * np.clip(d / r, 0, 1))[..., None]
        _stamp(rgba, inside, col)
        _stamp(rgba, stalk & ~inside, base * depth * 0.6)
    return rgba


def pine_card(size=512, seed=121):
    """a black pine's needle pad from above: twigs out from the middle, bundles of needles along them, yellow-green
    tips, dark inside"""
    rng = np.random.default_rng(seed)
    rgba = np.zeros((size, size, 4))
    c = size / 2
    for t in range(13):
        a0 = 2 * math.pi * t / 13 + rng.uniform(-0.15, 0.15)
        L = rng.uniform(0.3, 0.44) * size
        for s in np.linspace(0.1, 1.0, 11):
            px = c + math.cos(a0) * L * s
            py = c + math.sin(a0) * L * s
            for q in range(44):
                b = rng.uniform(0, 2 * math.pi)
                ln = rng.uniform(0.04, 0.075) * size
                g = rng.uniform(0.8, 1.1)
                for tt in np.linspace(0, 1, int(ln) + 2):
                    x, y = int(px + math.cos(b) * ln * tt), int(py + math.sin(b) * ln * tt)
                    if 0 <= x < size and 0 <= y < size:
                        col = lerp(C(26, 46, 26), C(84, 110, 44), 0.35 + 0.65 * tt * s) * g
                        rgba[y, x, :3] = col
                        rgba[y, x, 3] = 255
                        if x + 1 < size and size > 256:
                            rgba[y, x + 1, :3] = col
                            rgba[y, x + 1, 3] = 255
    return rgba


def fern_card(size=512, seed=131):
    """a fern frond along v (stalk at the bottom, v 1): alternating pinnae of small leaflets, tapering to the tip"""
    rng = np.random.default_rng(seed)
    rgba = np.zeros((size, size, 4))
    yy, xx = np.mgrid[0:size, 0:size] + 0.5
    cx = size / 2
    stalk = (np.abs(xx - cx - 6 * np.sin(yy / size * 3)) < 2.2) & (yy > size * 0.04)
    _stamp(rgba, stalk, C(70, 92, 36))
    for k, y0 in enumerate(np.linspace(size * 0.92, size * 0.08, 26)):
        t = 1 - y0 / size        # 0 at the base, 1 at the tip
        L = size * 0.42 * math.sin(math.pi * min(1.0, 0.15 + t * 0.95)) * (1 - 0.5 * t)
        for side in (-1, 1):
            ang = side * (0.95 - 0.3 * t) + rng.uniform(-0.06, 0.06)
            sx, sy = cx + 6 * math.sin(y0 / size * 3), y0 + side * 3
            for j, s in enumerate(np.linspace(0.08, 1.0, 9)):
                lx = sx + math.sin(ang) * L * s
                ly = sy - math.cos(ang) * L * s * 0.45 - L * s * 0.12
                lr = (1 - 0.7 * s) * size * 0.018 + 1.5
                m = ((xx - lx) / (lr * 1.6)) ** 2 + ((yy - ly) / lr) ** 2 < 1
                g = lerp(C(42, 74, 26), C(102, 136, 46), 0.3 + 0.5 * s + 0.2 * rng.random())
                _stamp(rgba, m, g)
    return rgba


def lily_card(size=256, seed=141):
    y, x = (np.mgrid[0:size, 0:size] + 0.5) / size * 2 - 1
    r = np.hypot(x, y)
    a = np.arctan2(y, x)
    inside = (r < 0.96) & ~((np.abs(a) < 0.14) & (r > 0.04))
    vein = (np.abs(np.sin(a * 11)) < 0.06) & (r > 0.1)
    n = tex_fbm((size, size), 4, seed, 4)
    col = lerp(C(40, 70, 28), C(84, 110, 40), 0.5 * n + 0.5 * (1 - r))
    col = lerp(col, C(120, 70, 40), 0.4 * sstep(0.85, 0.96, r) * (n > 0.5))   # browned rim
    col[vein] *= 1.2
    rgba = np.zeros((size, size, 4))
    rgba[..., :3] = col
    rgba[..., 3] = np.where(inside, 255, 0)
    return rgba


def flower_card(size=256, seed=151):
    """a water lily from above: two rings of pointed pink-white petals and a yellow heart"""
    rng = np.random.default_rng(seed)
    y, x = (np.mgrid[0:size, 0:size] + 0.5) / size * 2 - 1
    r = np.hypot(x, y)
    a = np.arctan2(y, x)
    rgba = np.zeros((size, size, 4))
    for ring, (n, R, off, col) in enumerate(((12, 0.95, 0.0, (232, 150, 176)), (10, 0.68, 0.3, (246, 206, 218)))):
        pa = ((a + off) * n / (2 * math.pi)) % 1.0
        w = 1 - np.abs(pa - 0.5) * 2         # 1 at a petal's middle
        petal = r < R * (0.35 + 0.65 * w ** 0.6)
        c = C(*col) * (0.75 + 0.25 * w[..., None]) * (0.85 + 0.15 * (r / R)[..., None])
        _stamp(rgba, petal, c)
    heart = r < 0.2
    _stamp(rgba, heart, C(236, 196, 60) * (0.8 + 0.2 * rng.random((size, size)))[..., None])
    return rgba


def koi_tex(size=256, seed=161):
    """a koi's skin (u round the body, v nose 0 .. tail 1): white with orange patches (kohaku), a few black (sanke)"""
    S = (size, size)
    u = np.repeat(((np.arange(size) + 0.5) / size)[None, :], size, 0)
    n = tex_fbm(S, (3, 2), seed, 4)
    orange = sstep(0.45, 0.52, n)
    col = lerp(C(240, 236, 226), C(232, 98, 28), orange)
    blk = sstep(0.78, 0.84, tex_fbm(S, 6, seed + 1, 3))
    col = lerp(col, C(22, 20, 20), blk)
    belly = sstep(0.35, 0.5, np.abs(u - 0.5) * 2) * 0 + sstep(0.2, 0.0, np.abs(u - 0.5))   # (u 0.5: the belly)
    col = lerp(col, C(244, 240, 232), 0.8 * belly)
    sc_F1, sc_F2, _ = tex_worley(S, (24, 12), seed + 2)
    col *= (0.96 + 0.04 * np.clip((sc_F2 - sc_F1) * 3, 0, 1))[..., None]
    return TexSet(col, 0.5 + 0.1 * (sc_F2 - sc_F1), 2.0, 0.35 + 0.1 * n)


def paper(size=256, seed=171):
    """shoji paper in a wooden lattice (the lanterns' fire boxes; an emissive texture: its colour is the glow)"""
    S = (size, size)
    n = tex_fbm(S, 16, seed, 4)
    fib = tex_fbm(S, (64, 4), seed + 1, 3)
    col = C(255, 226, 168) * (0.9 + 0.1 * n[..., None]) * (0.94 + 0.06 * fib[..., None])
    y, x = np.mgrid[0:size, 0:size] / size
    hot = 1 - 0.35 * np.hypot(x - 0.5, (y - 0.55) * 1.3)
    col = col * hot[..., None]
    lat = (np.abs(((x * 3) % 1.0) - 0.5) > 0.46) | (np.abs(((y * 4) % 1.0) - 0.5) > 0.46) | (x < 0.03) | (x > 0.97)
    col[lat] = (54, 34, 20)
    return col


def fall_opaque(w=256, h=1024, seed=181):
    """the traced waterfall's own colour: bright aerated streaks over darker clear water, streaked down v"""
    S = (h, w)
    st = tex_fbm(S, (2, 16), seed, 5)
    st2 = tex_fbm(S, (1, 48), seed + 1, 3)
    m = sstep(0.42, 0.82, 0.6 * st + 0.4 * st2)
    col = lerp(C(70, 96, 102), C(232, 240, 244), m)
    return TexSet(col, 0.5 + 0.3 * m, 2.0, 0.08 + 0.15 * m)


def fall_sheet(w=256, h=1024, seed=191, density=1.0):
    """a scrolled blend sheet: white streaks, alpha their density"""
    S = (h, w)
    st = tex_fbm(S, (3, 20), seed, 5)
    st2 = tex_fbm(S, (2, 64), seed + 1, 3)
    a = np.clip((0.55 * st + 0.45 * st2 - 0.3) * 1.9 * density, 0, 1)
    col = np.zeros((h, w, 4))
    col[..., :3] = lerp(C(200, 222, 230), C(250, 252, 252), a)
    col[..., 3] = a * 255
    return col


def fall_flow(w=512, h=2048, seed=241, sheet=False, density=1.0):
    """v4 falling water (11.20), streaked down v and tiling: long fine streaks, ropes of aerated water, clumps and
    elongated droplet blobs over darker clear water. The body (sheet False): a TexSet, the clear parts dark and glossy,
    the white parts rough; a sheet: RGBA, alpha the white water's density (the clear parts let the rock through)"""
    S = (h, w)
    streak = tex_fbm(S, (8, 40), seed, 5)
    rope = tex_fbm(S, (2, 10), seed + 1, 4, ridged=True)
    clump = tex_fbm(S, (24, 24), seed + 2, 4)
    F1, _, _ = tex_worley(S, (160, 48), seed + 3, stretch=(0.45, 1.0))
    blob = np.clip(1 - F1 / 0.55, 0, 1) ** 1.5
    # thin bright filaments (sharp, a few texels wide) and fine droplet streaks: the detail a close look needs
    fil = tex_fbm(S, (6, 96), seed + 5, 3, ridged=True)
    fil = sstep(0.55, 0.9, fil)
    F2, _, _ = tex_worley(S, (256, 96), seed + 6, stretch=(0.2, 1.0))
    drop = np.clip(1 - F2 / 0.35, 0, 1) ** 2
    d = 0.5 * streak + 0.35 * rope + 0.3 * clump * streak + 0.35 * blob * clump - 0.3
    d = np.clip(d * 1.6 * density + 0.4 * fil * (0.4 + streak) + 0.5 * drop * clump + 0.25 * blob, 0, 1)
    white = sstep(0.18, 0.8, d)
    fine = tex_fbm(S, (8, 128), seed + 4, 2)
    col = lerp(C(46, 66, 72), C(236, 243, 246), white) * (0.9 + 0.2 * fine[..., None])
    if sheet:
        out = np.zeros((h, w, 4))
        out[..., :3] = lerp(C(170, 196, 204), C(248, 251, 252), white)
        out[..., 3] = np.clip(white * 1.15, 0, 1) * 255
        return out
    return TexSet(col, 0.35 + 0.5 * d + 0.1 * fine, 3.0, 0.05 + 0.4 * white)


def tex_fbm_warp(shape, freq, seed, warp, octaves=4, gain=0.5, ridged=False):
    """tex_fbm with each row's x shifted by warp (h, w) (in texture widths; the warp must tile): strands that wander"""
    h, w = shape
    fy, fx = freq
    y, x = np.mgrid[0:h, 0:w]
    xs = x / w + warp
    acc, amp, tot = np.zeros(shape), 1.0, 0.0
    for o in range(octaves):
        py, px = fy * 2 ** o, fx * 2 ** o
        n = lattice(np.dstack([y / h * py, xs * px]), seed + 101 * o, period=(py, px))
        if ridged:
            n = 1 - np.abs(2 * n - 1)
            n = n * n
        acc += amp * n
        tot += amp
        amp *= gain
    v = acc / tot
    return (v - v.min()) / max(v.max() - v.min(), 1e-9)


def fall_flow5(w=1024, h=4096, seed=341, sheet=False, density=1.0, cover=0.6):
    """v5 falling water (11.22) for close views, streaked down v and tiling: the water as fibres, not blobs. Fine
    wandering strands (ridged, a few texels wide), lanes of clear and aerated water, surges (denser bands across the
    fall that the scroll carries down), long stretched droplet streaks, a fine grain. The body (sheet False): a TexSet
    (the clear lanes dark and glossy, the white water rough, strands in the height); a sheet: RGBA, alpha the white
    water's density, its clear lanes open (the body and the rock show through). cover x density: the share of white water
    (the density's level set by its quantile: the strands' structure kept, v4's coverage matched; a first cut left 0.35)"""
    S = (h, w)
    meander = 0.035 * (tex_fbm(S, (3, 2), seed, 3) - 0.5) + 0.012 * (tex_fbm(S, (12, 6), seed + 1, 2) - 0.5)
    lanes = tex_fbm_warp(S, (2, 14), seed + 2, meander, 4)
    strand = tex_fbm_warp(S, (5, 150), seed + 3, meander, 3, ridged=True)
    strand2 = tex_fbm_warp(S, (8, 320), seed + 4, meander * 1.3, 2, ridged=True)
    surge = tex_fbm(S, (12, 3), seed + 5, 3)
    F1, _, _ = tex_worley(S, (96, 140), seed + 6, stretch=(0.1, 1.0))
    drop = np.clip(1 - F1 / 0.3, 0, 1) ** 2
    grain = tex_fbm(S, (24, 256), seed + 7, 2)
    fil = sstep(0.55, 0.92, strand) * (0.55 + 0.45 * lanes) + 0.5 * sstep(0.6, 0.95, strand2)
    d = 0.75 * lanes + 0.4 * (surge - 0.5) + 0.45 * fil + 0.5 * drop * sstep(0.3, 0.7, lanes)
    d = np.clip((d - np.quantile(d, 1 - cover * density)) * 1.5 + 0.5, 0, 1)
    white = sstep(0.15, 0.85, d) * (0.85 + 0.15 * grain)
    if sheet:
        out = np.zeros((h, w, 4))
        out[..., :3] = lerp(C(168, 194, 204), C(250, 252, 253), white)
        out[..., 3] = np.clip(white * 1.2, 0, 1) * 255
        return out
    col = lerp(C(40, 60, 68), C(238, 244, 247), white) * (0.92 + 0.16 * grain[..., None])
    return TexSet(col, 0.6 * d + 0.4 * fil, 3.0, 0.08 + 0.55 * white)


def foam5(size=1024, seed=351, cover=0.48):
    """v5 churning whitewater (11.22, blend): dense bubbly foam near the plunge (v 0) breaking into lace (the net of
    foam between dark open cells) farther out, bubbles at two scales, torn into patches at no single repeat; alpha
    fading toward v 1"""
    S = (size, size)
    v = vband(S)
    wy = tex_fbm(S, (4, 4), seed + 9, 3) - 0.5
    F1, F2, _ = tex_worley(S, (18, 26), seed, stretch=(0.8, 1.0))
    G1, G2, _ = tex_worley(S, (44, 60), seed + 5)
    lace = np.maximum(sstep(0.13, 0.02, F2 - F1), 0.5 * sstep(0.1, 0.02, G2 - G1))
    H1, _, _ = tex_worley(S, 150, seed + 1)
    fine = np.clip(1 - H1 / 0.4, 0, 1)
    patch = tex_fbm(S, (3, 5), seed + 2, 5)
    tear = tex_fbm(S, (10, 14), seed + 4, 4)
    streak = tex_fbm(S, (2, 12), seed + 3, 3)
    def alpha(c):
        dense = np.clip((patch - c + 0.4 * (0.5 - v) + 0.2 * wy) * 2.2, 0, 1)
        a = dense * (0.75 + 0.25 * fine) + (1 - dense) * lace * sstep(0.45, 0.8, 0.6 * patch + 0.6 * tear) * (0.5 + 0.5 * streak)
        a = np.clip(a * (0.8 + 0.4 * tear), 0, 1)
        return dense, a * sstep(1.0, 0.6, v) * sstep(0.0, 0.04, v)
    lo, hi = -0.5, 1.0      # the level giving the mean alpha cover (v4's foam2: 0.49)
    for _ in range(14):
        c = (lo + hi) / 2
        lo, hi = (c, hi) if alpha(c)[1].mean() > cover else (lo, c)
    dense, a = alpha((lo + hi) / 2)
    col = np.zeros((size, size, 4))
    col[..., :3] = lerp(C(186, 204, 212), C(252, 253, 252), np.clip(0.6 * dense + 0.4 * fine + 0.2 * lace, 0, 1))
    col[..., 3] = a * 255
    return col


def mist5(size=256, seed=211, spray=False):
    """v5 mist and spray (11.22, blend): mist's billows (spray: finer, with droplets) tiling, with no edge window: the
    cards' vertices carry it (their texture scrolls; a window in the texture slid with it and cut hard edges at the
    cards' sides)"""
    S = (size, size)
    if spray:
        n = tex_fbm(S, 6, seed, 5)
        F1, _, _ = tex_worley(S, 48, seed + 1)
        a = np.clip((n - 0.3) * 1.2 + np.clip(1 - F1 / 0.25, 0, 1) * 0.5, 0, 1) * 0.5
    else:
        a = np.clip((tex_fbm(S, 4, seed, 5) - 0.25) * 1.3, 0, 1) * 0.55
    col = np.zeros((size, size, 4))
    col[..., :3] = 246 if spray else 244
    col[..., 3] = a * 255
    return col


def foam2(size=512, seed=251):
    """v4 churning whitewater (blend): dense bubble clusters and streaks spreading out (v: away from the plunge),
    alpha fading toward v 1"""
    S = (size, size)
    v = vband(S)
    F1, F2, _ = tex_worley(S, 40, seed)
    bub = np.clip(1 - F1 / 0.5, 0, 1)
    rim = np.clip((F2 - F1) * 3, 0, 1)
    n = tex_fbm(S, (6, 10), seed + 1, 5)
    st = tex_fbm(S, (24, 3), seed + 2, 4)
    a = np.clip((0.75 * n + 0.35 * bub + 0.25 * st - 0.3) * 2.4, 0, 1) * (1 - 0.6 * (1 - rim) * sstep(0.4, 1.0, v))
    a *= sstep(1.0, 0.5, v) * sstep(0.0, 0.05, v)
    col = np.zeros((size, size, 4))
    col[..., :3] = lerp(C(196, 214, 220), C(252, 253, 252), np.clip(bub + 0.3 * n, 0, 1))
    col[..., 3] = a * 255
    return col


def spray(size=256, seed=261):
    """v4 spray (blend): fine droplets and haze, softer and finer than mist, alpha to zero at the card's edges"""
    S = (size, size)
    y, x = (np.mgrid[0:size, 0:size] + 0.5) / size * 2 - 1
    n = tex_fbm(S, 6, seed, 5)
    F1, _, _ = tex_worley(S, 48, seed + 1)
    drops = np.clip(1 - F1 / 0.25, 0, 1)
    edge = sstep(1.0, 0.35, np.hypot(x, y))
    a = np.clip((n - 0.3) * 1.2 + drops * 0.5, 0, 1) * edge * 0.5
    col = np.zeros((size, size, 4))
    col[..., :3] = 246
    col[..., 3] = a * 255
    return col


def foam(size=512, seed=201):
    """churning foam (blend): bubble clusters, alpha by density, fading toward v 1 (the outer edge of a ring)"""
    S = (size, size)
    v = vband(S)
    F1, F2, _ = tex_worley(S, 30, seed)
    bub = np.clip(1 - F1 / 0.6, 0, 1)
    n = tex_fbm(S, (4, 8), seed + 1, 5)
    a = np.clip((0.7 * n + 0.4 * bub - 0.35) * 2.2, 0, 1) * sstep(1.0, 0.45, v) * sstep(0.0, 0.08, v)
    col = np.zeros((size, size, 4))
    col[..., :3] = lerp(C(206, 220, 224), C(252, 252, 250), bub)
    col[..., 3] = a * 255
    return col


def mist(size=256, seed=211):
    """soft spray (blend): billowing noise, alpha falling to zero at the card's edges"""
    S = (size, size)
    y, x = (np.mgrid[0:size, 0:size] + 0.5) / size * 2 - 1
    n = tex_fbm(S, 4, seed, 5)
    edge = sstep(1.0, 0.45, np.hypot(x, y * 1.1))
    a = np.clip((n - 0.25) * 1.3, 0, 1) * edge * 0.55
    col = np.zeros((size, size, 4))
    col[..., :3] = 244
    col[..., 3] = a * 255
    return col


def grass_card(size=256, seed=221, flowers=False, cols=((72, 104, 34), (96, 128, 44), (118, 140, 56))):
    rng = np.random.default_rng(seed)
    rgba = np.zeros((size, size, 4))
    y, x = np.mgrid[0:size, 0:size] + 0.5
    for _ in range(30):
        x0 = rng.uniform(0.22, 0.78) * size
        lean = rng.uniform(-0.45, 0.45) * size
        hgt = rng.uniform(0.4, 0.98) * size
        t = np.clip((size - y) / hgt, 0, 1)
        cx = x0 + lean * t * t
        wd = rng.uniform(1.4, 3.2) * (1 - t) + 0.4
        inside = (np.abs(x - cx) < wd) & (size - y < hgt)
        c = C(*cols[rng.integers(len(cols))]) * (0.7 + 0.45 * t)[..., None]
        _stamp(rgba, inside, c)
        if flowers and rng.random() < 0.2:
            fy, fx = size - hgt, x0 + lean
            fl = np.hypot(x - fx, (y - fy) * 1.3) < size * 0.035
            _stamp(rgba, fl, C(112, 60, 170) * rng.uniform(0.85, 1.1))
            fl2 = np.hypot(x - fx, (y - fy - size * 0.02) * 2.0) < size * 0.012
            _stamp(rgba, fl2, C(236, 210, 80))
    return rgba


def leaf_card(size=128, seed=231):
    """one fallen maple leaf (floating on the pond)"""
    return maple_card(size, seed, palette=((190, 44, 18), (214, 84, 24))) if False else _one_leaf(size, seed)


def _one_leaf(size, seed):
    rng = np.random.default_rng(seed)
    yy, xx = np.mgrid[0:size, 0:size] + 0.5
    c = size / 2
    dx, dy = xx - c, yy - c
    a = np.arctan2(dy, dx) - math.pi / 2
    d = np.hypot(dx, dy)
    lobes = 0.42 + 0.58 * np.abs(np.cos(3.5 * a)) ** 1.6
    back = sstep(0.6, 1.0, np.abs(((a + math.pi) % (2 * math.pi)) - math.pi) / math.pi)
    inside = d < size * 0.45 * lobes * (1 - 0.45 * back)
    rgba = np.zeros((size, size, 4))
    col = lerp(C(186, 40, 18), C(220, 110, 30), tex_fbm((size, size), 2, seed, 3))
    _stamp(rgba, inside, col)
    return rgba


# ------------------------------------------------------------------ geometry kit (Quake units, z up)

def orient(P, N, T):
    """triangles turned counter-clockwise about their vertices' mean normal (outward)"""
    T = np.asarray(T).copy()
    if not len(T):
        return T
    g = np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]])
    nm = N[T[:, 0]] + N[T[:, 1]] + N[T[:, 2]]
    flip = np.einsum('ij,ij->i', g, nm) < 0
    T[flip] = T[flip][:, ::-1]
    return T


def mesh(P, N, U, T):
    P, N, U = np.asarray(P, float), np.asarray(N, float), np.asarray(U, float)
    N = N / np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-9)
    return P, N, U, orient(P, N, np.asarray(T, np.int64).reshape(-1, 3))


def merge(*gs):
    gs = [g for g in gs if g is not None and len(g[0])]
    P, N, U, T, o = [], [], [], [], 0
    for g in gs:
        P.append(g[0])
        N.append(g[1])
        U.append(g[2])
        T.append(np.asarray(g[3]) + o)
        o += len(g[0])
    return np.concatenate(P), np.concatenate(N), np.concatenate(U), np.concatenate(T)


def smooth_normals(P, T):
    N = np.zeros_like(P)
    fn = np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]])
    for q in range(3):
        np.add.at(N, T[:, q], fn)
    return N / np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-9)


def path_frames(path, side_hint):
    """per point of a polyline: tangent, side (side_hint made perpendicular), up = tangent x side"""
    path = np.asarray(path, float)
    T = np.gradient(path, axis=0)
    T /= np.linalg.norm(T, axis=1, keepdims=True)
    s = np.asarray(side_hint, float)
    if s.ndim == 1:
        s = np.tile(s, (len(path), 1))
    S = s - np.einsum('ij,ij->i', s, T)[:, None] * T
    S /= np.linalg.norm(S, axis=1, keepdims=True)
    U = np.cross(T, S)
    return T, S, U


def sweep(path, side_hint, w, h, chamfer=None, uscale=64.0, u0=0.0, caps=True, centre=(0.0, 0.0)):
    """a chamfered rectangular member along a polyline: w across (side), h (up), centred on the path + centre
    (side, up). UVs: the member convention (main faces v 0..0.8, chamfers 0.82..0.98, u along / uscale)"""
    path = np.asarray(path, float)
    Tn, S, Up = path_frames(path, side_hint)
    c = min(w, h) * 0.12 if chamfer is None else chamfer
    hw, hh = w / 2, h / 2
    prof = [(hw - c, hh), (-hw + c, hh), (-hw, hh - c), (-hw, -hh + c), (-hw + c, -hh), (hw - c, -hh), (hw, -hh + c),
            (hw, hh - c)]
    prof = [(a + centre[0], b + centre[1]) for a, b in prof]
    L = np.r_[0, np.cumsum(np.linalg.norm(np.diff(path, axis=0), axis=1))]
    P, N, U, T = [], [], [], []
    for f in range(8):
        (a0, b0), (a1, b1) = prof[f], prof[(f + 1) % 8]
        main = f % 2 == 0
        if not main and c <= 0:
            continue
        nd = np.array([b1 - b0, -(a1 - a0)])      # outward in (side, up) for this winding
        mid = np.array([(a0 + a1) / 2 - centre[0], (b0 + b1) / 2 - centre[1]])
        if np.dot(nd, mid) < 0:
            nd = -nd
        nd /= np.linalg.norm(nd)
        vr = (0.0, 0.8) if main else (0.82, 0.98)
        base = len(P)
        for k in range(len(path)):
            n = S[k] * nd[0] + Up[k] * nd[1]
            for (a, b), vv in (((a0, b0), vr[0]), ((a1, b1), vr[1])):
                P.append(path[k] + S[k] * a + Up[k] * b)
                N.append(n)
                U.append((L[k] / uscale + u0 + f * 0.37, vv))
        for k in range(len(path) - 1):
            i = base + 2 * k
            T += [(i, i + 2, i + 1), (i + 1, i + 2, i + 3)]
    if caps:
        for k, sgn in ((0, -1), (len(path) - 1, 1)):
            base = len(P)
            for a, b in prof:
                P.append(path[k] + S[k] * a + Up[k] * b)
                N.append(Tn[k] * sgn)
                U.append(((a + hw) / max(w, h) * 0.8, (b + hh) / max(w, h) * 0.8))
            for q in range(1, 7):
                T.append((base, base + q, base + q + 1))
    return mesh(P, N, U, T)


def member(p0, p1, side_hint, w, h, **kw):
    return sweep(np.array([p0, p1], float), side_hint, w, h, **kw)


def lathe(c, prof, seg=16, flat=False, urep=1.0, v0=0.0, v1=1.0, axis=None, squash=(1.0, 1.0)):
    """a surface of revolution about z through c: prof [(r, z)] from the bottom up; flat: faceted (a hexagonal lantern);
    u round (urep repeats), v along the profile from v1 (bottom) to v0 (top); axis: a 3x3 rotation of the local frame"""
    prof = np.asarray(prof, float)
    L = np.r_[0, np.cumsum(np.hypot(np.diff(prof[:, 0]), np.diff(prof[:, 1])))]
    L = L / max(L[-1], 1e-9)
    R = np.eye(3) if axis is None else np.asarray(axis, float)
    P, N, U, T = [], [], [], []
    # profile normals (in the r-z plane), smooth along the profile
    dr, dz = np.gradient(prof[:, 0]), np.gradient(prof[:, 1])
    pn = np.c_[dz, -dr]
    pn /= np.maximum(np.linalg.norm(pn, axis=1, keepdims=True), 1e-9)
    if flat:
        for i in range(seg):
            a0, a1 = 2 * math.pi * i / seg, 2 * math.pi * (i + 1) / seg
            am = (a0 + a1) / 2
            base = len(P)
            for j in range(len(prof)):
                r, z = prof[j]
                for a, uu in ((a0, i / seg), (a1, (i + 1) / seg)):
                    p = np.array([r * math.cos(a) * squash[0], r * math.sin(a) * squash[1], z])
                    n = np.array([pn[j, 0] * math.cos(am) * math.cos(math.pi / seg), pn[j, 0] * math.sin(am) * math.cos(math.pi / seg), pn[j, 1]])
                    P.append(np.asarray(c) + R @ p)
                    N.append(R @ n)
                    U.append((uu * urep, v1 + (v0 - v1) * L[j]))
            for j in range(len(prof) - 1):
                q = base + 2 * j
                T += [(q, q + 1, q + 2), (q + 1, q + 3, q + 2)]
    else:
        for j in range(len(prof)):
            r, z = prof[j]
            for i in range(seg + 1):
                a = 2 * math.pi * i / seg
                p = np.array([r * math.cos(a) * squash[0], r * math.sin(a) * squash[1], z])
                n = np.array([pn[j, 0] * math.cos(a) / squash[0], pn[j, 0] * math.sin(a) / squash[1], pn[j, 1]])
                P.append(np.asarray(c) + R @ p)
                N.append(R @ n)
                U.append((i / seg * urep, v1 + (v0 - v1) * L[j]))
        W = seg + 1
        for j in range(len(prof) - 1):
            for i in range(seg):
                a, b = j * W + i, j * W + i + 1
                T += [(a, b, a + W), (b, b + W, a + W)]
    return mesh(P, N, U, T)


def tube(path, radii, seg=8, urep=1.0, vscale=64.0, v0=0.0):
    """a tapering round tube along a polyline (branches, trunks): u round, v along / vscale"""
    path = np.asarray(path, float)
    Tn, S, Up = path_frames(path, (0.37, 0.71, 0.2) if True else None)
    L = np.r_[0, np.cumsum(np.linalg.norm(np.diff(path, axis=0), axis=1))]
    P, N, U, T = [], [], [], []
    for k in range(len(path)):
        for i in range(seg + 1):
            a = 2 * math.pi * i / seg
            n = S[k] * math.cos(a) + Up[k] * math.sin(a)
            P.append(path[k] + n * radii[k])
            N.append(n)
            U.append((i / seg * urep, v0 + L[k] / vscale))
    W = seg + 1
    for k in range(len(path) - 1):
        for i in range(seg):
            a, b = k * W + i, k * W + i + 1
            T += [(a, b, a + W), (b, b + W, a + W)]
    return mesh(P, N, U, T)


def card(c, a, b, uv=((0, 1), (1, 1), (1, 0), (0, 0))):
    """a quad c +- a +- b (a along u, b along -v); its normal a x b"""
    c, a, b = (np.asarray(x, float) for x in (c, a, b))
    n = np.cross(a, b)
    n /= np.linalg.norm(n)
    P = [c - a - b, c + a - b, c + a + b, c - a + b]
    return mesh(P, [n] * 4, uv, [(0, 1, 2), (0, 2, 3)])


def icosphere(sub):
    t = (1 + 5 ** 0.5) / 2
    V = [(-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t), (0, -1, -t), (0, 1, -t), (t, 0, -1),
         (t, 0, 1), (-t, 0, -1), (-t, 0, 1)]
    F = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6),
         (7, 1, 8), (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7),
         (9, 8, 1)]
    V = [np.array(v, float) / np.linalg.norm(v) for v in V]
    for _ in range(sub):
        cache, F2 = {}, []

        def mid(i, j):
            k = (min(i, j), max(i, j))
            if k not in cache:
                m = V[i] + V[j]
                V.append(m / np.linalg.norm(m))
                cache[k] = len(V) - 1
            return cache[k]
        for a, b, c in F:
            ab, bc, ca = mid(a, b), mid(b, c), mid(c, a)
            F2 += [(a, ab, ca), (b, bc, ab), (c, ca, bc), (ab, bc, ca)]
        F = F2
    return np.array(V), np.array(F)


_ICO = {}
ROCK_TILE = float(os.environ.get('WF_ROCK_TILE', '220'))     # units round a rock per texture repeat


def rock(c, r, seed, wz, sub=4, cuts=5, rough=0.14, flat=None, bottom=None, cap_nz=0.62, moss=1.0, uv_world=96.0):
    """a natural rock: an ellipsoid cut by a few planes (facets), displaced by ridged and plain fBm, its top cut level
    at flat (a stepping stone) and its bottom at bottom. Returns (body, cap): the body has the zone UVs (see the module
    doc; wz the water's height), the cap (up-facing triangles above the water; None for flat stones and moss 0) has
    world-planar UVs for the moss material."""
    if sub not in _ICO:
        _ICO[sub] = icosphere(sub)
    D, F = _ICO[sub]
    rng = np.random.default_rng(seed)
    r = np.asarray(r, float)
    p = D * r
    for _ in range(cuts):
        n = rng.normal(size=3)
        n[2] = abs(n[2]) * 0.6 + 0.2 if rng.random() < 0.6 else n[2] * 0.3
        n /= np.linalg.norm(n)
        d = rng.uniform(0.55, 0.85) * np.linalg.norm(r * n) / np.linalg.norm(n)
        d = rng.uniform(0.6, 0.88) * np.abs(p @ n).max()
        over = np.maximum(0, p @ n - d)
        p = p - over[:, None] * n * 0.85
    q = D * 1.7 + rng.uniform(0, 50, 3)
    disp = 0.6 * (fbm_pts(q, seed + 7, 4) - 0.5) + 0.5 * (fbm_pts(q * 1.8, seed + 8, 3, ridged=True) - 0.4)
    nrm0 = smooth_normals(p, F)
    p = p + nrm0 * (disp * rough * r.mean())[:, None]
    p = p + np.asarray(c, float)
    if flat is not None:
        over = p[:, 2] > flat
        p[over, 2] = flat + (p[over, 2] - flat) * 0.03
    if bottom is not None:
        p[:, 2] = np.maximum(p[:, 2], bottom)
    N = smooth_normals(p, F)
    # zone v from the height over the water and how much a vertex faces up
    hw = p[:, 2] - wz
    top = max(p[:, 2].max() - wz, 4.0)
    vdry = 0.66 - 0.32 * np.clip((hw - 2) / max(top - 2, 1e-3), 0, 1)
    vwet = 0.66 + 0.34 * np.clip((2 - hw) / 18, 0, 1)
    v = np.where(hw < 2, vwet, vdry)
    m = sstep(0.25, 0.7, N[:, 2]) * sstep(4, 10, hw) * moss
    if flat is not None:
        v = np.where(p[:, 2] > flat - 0.6, 0.18 + 0.1 * np.clip((flat - p[:, 2]) / 0.6, 0, 1), v)   # the worn flat top
        m = m * 0
    v = v * (1 - m) + 0.1 * m
    cc = np.asarray(c, float)
    ang = np.arctan2(p[:, 1] - cc[1], p[:, 0] - cc[0]) / (2 * math.pi) + 0.5
    rep = max(1, int(round(2 * math.pi * r[:2].mean() / ROCK_TILE)))
    u = ang * rep
    # the cap
    cen = p[F].mean(1)
    fn = np.cross(p[F[:, 1]] - p[F[:, 0]], p[F[:, 2]] - p[F[:, 0]])
    fn /= np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-9)
    if flat is not None:
        is_cap = p[F][:, :, 2].min(1) > flat - 0.5      # the worn flat top: planar UVs (a separate material)
    else:
        is_cap = (fn[:, 2] > cap_nz) & (cen[:, 2] > wz + 8) & (moss > 0)
    body_F, cap_F = F[~is_cap], F[is_cap]
    # body: seams fixed (triangles across u 0 / rep get their low corners a copy at u + rep)
    P, Nn, U = list(p), list(N), [np.array([uu, vv]) for uu, vv in zip(u, v)]
    BF = body_F.copy()
    spread = u[BF].max(1) - u[BF].min(1)
    for ti in np.nonzero(spread > rep * 0.5)[0]:
        for q_ in range(3):
            vi = BF[ti, q_]
            if u[vi] < rep * 0.5:
                P.append(p[vi])
                Nn.append(N[vi])
                U.append(np.array([u[vi] + rep, v[vi]]))
                BF[ti, q_] = len(P) - 1
    body = compact(mesh(P, Nn, U, BF))
    cap = None
    if len(cap_F):
        cap = compact(mesh(p, N, np.c_[p[:, 0] / uv_world, -p[:, 1] / uv_world], cap_F))
    return body, cap


def compact(g):
    P, N, U, T = g
    used = np.unique(T)
    remap = -np.ones(len(P), np.int64)
    remap[used] = np.arange(len(used))
    return P[used], N[used], U[used], remap[T]


def grid_mesh(X, Y, Z, U, V):
    """a grid surface from (rows, cols) arrays of positions and uvs; normals from the faces"""
    R, Cn = X.shape
    P = np.c_[X.ravel(), Y.ravel(), Z.ravel()]
    UV = np.c_[U.ravel(), V.ravel()]
    i = np.arange(R - 1)[:, None] * Cn + np.arange(Cn - 1)[None, :]
    i = i.ravel()
    T = np.r_[np.c_[i, i + 1, i + Cn], np.c_[i + 1, i + Cn + 1, i + Cn]]
    return P, UV, T


def split_by(P, UV, T, N, labels, k):
    """the triangles labelled k as a compact mesh"""
    sel = T[labels == k]
    if not len(sel):
        return None
    return compact(mesh(P, N, UV, sel))
