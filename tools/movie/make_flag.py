"""make_flag.py: the movie's carried CTF flag, a cloth banner on a pole, built from nothing (procedural mesh and textures,
no source asset): a Ghoul2 model on a two-bone skeleton of its own, a cloth sidecar (SKA1 v2, docs/cloth/FORMAT.md) the
renderer's cloth solver drives, and red and blue skins.

Model frame (glm units = game units): origin at the pole's foot, +Z up the pole, +X the carrier's forward, the banner
flies toward -X. Every vertex is skinned to `pelvis` (the skeleton's one moving bone, identity in its one frame), so the
entity transform the cgame gives is the flag's whole pose and the cloth feels the carrier's run through it.

  python -I tools/movie/make_flag.py --out <levelport root>/movie-clips-20261128/flag/pack [--pk3 zz_xen_flag.pk3]
"""
import argparse
import io
import math
import os
import sys
import zipfile

import numpy as np
from PIL import Image

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(REPO, 'tools', 'cloth', 'pipeline', 'model'))
sys.path.insert(0, os.path.join(REPO, 'tools', 'cloth', 'pipeline', 'asset'))
sys.path.insert(0, os.path.join(REPO, 'tools', 'cloth', 'pipeline', 'skeleton'))
import jka  # noqa: E402
import jkagla  # noqa: E402
import skaio  # noqa: E402

K = 100.0 / 37.5            # cm per glm unit (the solver's tuning is in cm)
DIR = 'models/flags/xen_flag'
GLA = DIR + '/xen_flag'

ap = argparse.ArgumentParser()
ap.add_argument('--out', required=True, help='folder that receives the pack tree (models/, shaders/)')
ap.add_argument('--pk3', default='', help='also write this pk3 (stored, no compression) beside --out')
ap.add_argument('--length', type=float, default=24.0, help='banner length from the pole (u)')
ap.add_argument('--height', type=float, default=16.0, help='banner height (u)')
ap.add_argument('--pole', type=float, default=54.0, help='pole length (u)')
ap.add_argument('--nx', type=int, default=19, help='particles along the length')
ap.add_argument('--nz', type=int, default=13, help='particles along the height')
ap.add_argument('--param', action='append', default=[], help='extra solver "key value" for the asset block')
ap.add_argument('--drag', type=float, default=0.30)
ap.add_argument('--lift', type=float, default=0.12)
ap.add_argument('--density', type=float, default=0.20, help='kg/m^2 of fabric')
ap.add_argument('--tex', type=int, default=1024)
ap.add_argument('--dye', type=float, default=1.0, help='albedo scale for the team colours and trim (linear)')
ap.add_argument('--alpha', type=float, default=0.5, help='material opacity (< 1: an alpha-blended stage that still writes depth)')
ap.add_argument('--sheen', type=float, default=0.2, help='sheen strength (team-tinted); 0 = no sheen lobe')
a = ap.parse_args()
OUT = a.out
os.makedirs(os.path.join(OUT, DIR), exist_ok=True)
os.makedirs(os.path.join(OUT, 'shaders'), exist_ok=True)

# ---------------------------------------------------------------- skeleton: model_root -> pelvis, one identity frame
I34 = np.hstack([np.eye(3), np.zeros((3, 1))])
bones = [dict(name='model_root', flags=0, parent=-1, base=I34, baseinv=I34, children=[1]),
         dict(name='pelvis', flags=0, parent=0, base=I34, baseinv=I34, children=[])]
pool = jkagla.encode(np.stack([I34, I34]))
jkagla.write(os.path.join(OUT, GLA + '.gla'), GLA, 1.0, bones, np.array([[0, 1]]), pool)
PELVIS = 1

# ---------------------------------------------------------------- banner particles
POLE_R = 0.55
TOP = a.pole - 3.0                       # banner top edge, under the finial
X0 = -POLE_R - 0.25                      # the sleeve edge, just off the pole
nx, nz = a.nx, a.nz
xs = X0 - np.linspace(0, a.length, nx)
zs = TOP - np.linspace(0, a.height, nz)
P = np.array([(x, 0.0, z) for z in zs for x in xs])          # row-major: k = j*nx + i (j down, i out)
N = len(P)
idx = lambda i, j: j * nx + i
T = []
for j in range(nz - 1):
    for i in range(nx - 1):
        p00, p10, p01, p11 = idx(i, j), idx(i + 1, j), idx(i, j + 1), idx(i + 1, j + 1)
        if (i + j) % 2 == 0:
            T += [(p00, p10, p11), (p00, p11, p01)]
        else:
            T += [(p00, p10, p01), (p10, p11, p01)]
T = np.array(T, np.int64)
# front = +Y side: orient each triangle so (b-a)x(c-a) points to +Y
e = np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]])
flip = e[:, 1] < 0
T[flip] = T[flip][:, [0, 2, 1]]
pinned = np.zeros(N, bool)
pinned[[idx(0, j) for j in range(nz)]] = True
maxDist = np.where(pinned, 0.0, 400.0).astype(np.float32)   # cm; free particles go wherever the constraints let them

# ---------------------------------------------------------------- render surfaces
UVU = (xs - X0) / (xs[-1] - X0)                                # 0 at the sleeve, 1 at the fly end
UVV = (TOP - zs) / a.height


def vert(co, n, uv):
    return dict(co=tuple(float(c) for c in co), n=tuple(float(c) for c in n), uv=(float(uv[0]), float(uv[1])), w=[1.0], b=[0])


SHELL = 0.06                                                   # u: half the fabric's drawn thickness
surfaces, wrap = [], []
for name, sgn in (('banner_f', 1.0), ('banner_b', -1.0)):
    vs = [vert(P[k] + (0, sgn * SHELL, 0), (0, sgn, 0), (UVU[k % nx], UVV[k // nx])) for k in range(N)]
    tris = T if sgn > 0 else T[:, [0, 2, 1]]
    # glm triangle order: the engine draws (a, b, c) front-facing when clockwise from the viewer = (c-a)x(b-a) out
    tris = tris[:, [0, 2, 1]]
    surfaces.append(dict(name=name, flags=0, shader=DIR + '/banner', parent=-1 if sgn > 0 else 0, verts=vs, tris=[tuple(int(x) for x in t) for t in tris], brefs=[PELVIS]))
    rt = np.stack([np.arange(N)] * 3, 1).astype(np.uint32)
    rw = np.zeros((N, 3), np.float32); rw[:, 0] = 1
    wrap.append((name, rt, rw, np.full(N, sgn * SHELL, np.float32), np.full(N, sgn, np.float32)))


def cylinder(r, z0, z1, seg=14, cap=True):
    V, F = [], []
    for k in range(2):
        z = (z0, z1)[k]
        for s in range(seg + 1):
            an = 2 * math.pi * s / seg
            V.append(vert((r * math.cos(an), r * math.sin(an), z), (math.cos(an), math.sin(an), 0), (s / seg, (z - z0) / max(z1 - z0, 1e-6) * 8)))
    for s in range(seg):
        a0, a1, b0, b1 = s, s + 1, seg + 1 + s, seg + 2 + s
        F += [(a0, b0, a1), (a1, b0, b1)]
    return V, F


def lathe(profile, seg=14, vscale=1.0):
    """profile: [(r, z)] bottom to top; normals from the profile's slope"""
    V, F = [], []
    pr = np.array(profile, float)
    for k, (r, z) in enumerate(pr):
        d = pr[min(k + 1, len(pr) - 1)] - pr[max(k - 1, 0)]
        nr, nz_ = d[1], -d[0]
        L = math.hypot(nr, nz_) or 1.0
        nr, nz_ = nr / L, nz_ / L
        for s in range(seg + 1):
            an = 2 * math.pi * s / seg
            V.append(vert((r * math.cos(an), r * math.sin(an), z), (nr * math.cos(an), nr * math.sin(an), nz_), (s / seg, z * vscale)))
    for k in range(len(pr) - 1):
        for s in range(seg):
            a0, a1 = k * (seg + 1) + s, k * (seg + 1) + s + 1
            b0, b1 = a0 + seg + 1, a1 + seg + 1
            F += [(a0, b0, a1), (a1, b0, b1)]
    return V, F


pv, pf = cylinder(POLE_R, 0.0, a.pole - 1.2)
surfaces.append(dict(name='pole', flags=0, shader=DIR + '/pole', parent=0, verts=pv, tris=pf, brefs=[PELVIS]))
# finial: a collar and a short tapered spike (plain brass)
fin = [(0.75, a.pole - 1.6), (0.85, a.pole - 1.2), (0.85, a.pole - 0.6), (0.6, a.pole - 0.3), (0.42, a.pole + 0.4),
       (0.30, a.pole + 1.6), (0.12, a.pole + 3.0), (0.0, a.pole + 3.6)]
fv, ff = lathe(fin, vscale=0.5)
# sleeve rings that hold the banner on (top, middle, bottom)
for zc in (TOP + 0.2, TOP - a.height * 0.5, TOP - a.height - 0.2):
    rv, rf = lathe([(0.62, zc - 0.35), (0.78, zc - 0.2), (0.78, zc + 0.2), (0.62, zc + 0.35)])
    ff += [(x + len(fv), y + len(fv), z + len(fv)) for x, y, z in rf]
    fv += rv
surfaces.append(dict(name='finial', flags=0, shader=DIR + '/brass', parent=0, verts=fv, tris=ff, brefs=[PELVIS]))
# Ghoul2 draws the root surface (0) and its descendants only: banner_f is the root, the rest hang under it
for s in surfaces:
    assert len(s['verts']) <= 1000, (s['name'], len(s['verts']))
jka.write_glm(os.path.join(OUT, DIR + '/model.glm'), DIR + '/model', GLA, len(bones), surfaces)

# ---------------------------------------------------------------- collider: the carrier's back and head, a box ahead of the pole
def box(x0, x1, y0, y1, z0, z1):
    V = np.array([(x, y, z) for x in (x0, x1) for y in (y0, y1) for z in (z0, z1)], float)
    F = [(0, 1, 3), (0, 3, 2), (4, 6, 7), (4, 7, 5), (0, 4, 5), (0, 5, 1), (2, 3, 7), (2, 7, 6), (0, 2, 6), (0, 6, 4), (1, 5, 7), (1, 7, 3)]
    F = np.array(F, np.int64)
    c = V.mean(0)
    n_ = np.cross(V[F[:, 2]] - V[F[:, 0]], V[F[:, 1]] - V[F[:, 0]])          # the asset's convention: (c-a)x(b-a) out
    out = V[F].mean(1) - c
    bad = np.einsum('ij,ij->i', n_, out) < 0
    F[bad] = F[bad][:, [0, 2, 1]]
    return V, F


def tess_box(x0, x1, y0, y1, z0, z1, edge=2.0):
    """a box with faces cut to edges <= edge (the contact search is per collider vertex and triangle)"""
    V, F = [], []
    faces = [((0, x0), 1, 2), ((0, x1), 1, 2), ((1, y0), 0, 2), ((1, y1), 0, 2), ((2, z0), 0, 1), ((2, z1), 0, 1)]
    lo = (x0, y0, z0); hi = (x1, y1, z1)
    for (ax, val), u, v in faces:
        nu = max(1, int(math.ceil((hi[u] - lo[u]) / edge))); nv = max(1, int(math.ceil((hi[v] - lo[v]) / edge)))
        base = len(V)
        for jj in range(nv + 1):
            for ii in range(nu + 1):
                p = [0.0, 0.0, 0.0]
                p[ax] = val; p[u] = lo[u] + (hi[u] - lo[u]) * ii / nu; p[v] = lo[v] + (hi[v] - lo[v]) * jj / nv
                V.append(p)
        for jj in range(nv):
            for ii in range(nu):
                q = base + jj * (nu + 1) + ii
                F += [(q, q + 1, q + nu + 2), (q, q + nu + 2, q + nu + 1)]
    V = np.array(V); F = np.array(F, np.int64)
    c = np.array([(x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2])
    n_ = np.cross(V[F[:, 2]] - V[F[:, 0]], V[F[:, 1]] - V[F[:, 0]])
    out = V[F].mean(1) - c
    bad = np.einsum('ij,ij->i', n_, out) < 0
    F[bad] = F[bad][:, [0, 2, 1]]
    return V, F


# torso from the pole's foot (lower back) to the shoulders, then the head; the pole rides just behind the back
cV1, cF1 = tess_box(1.2, 13.0, -9.0, 9.0, 0.0, 30.0, 3.0)
cV2, cF2 = tess_box(3.0, 11.0, -4.5, 4.5, 30.0, 42.0, 3.0)
col_P = np.vstack([cV1, cV2]) * K
col_T = np.vstack([cF1, cF2 + len(cV1)])
col_B = np.full((len(col_P), 4), -1, np.int32); col_B[:, 0] = PELVIS
col_W = np.zeros((len(col_P), 4), np.float32); col_W[:, 0] = 1

# ---------------------------------------------------------------- cloth asset
skB = np.full((N, 4), -1, np.int32); skB[:, 0] = PELVIS
skW = np.zeros((N, 4), np.float32); skW[:, 0] = 1
refInv = np.stack([np.eye(4), np.eye(4)]).astype(np.float32)
# config: gravity xyz, density, minPerParticleMass, edge, bend, area, tetherStiffness, drag, lift
config = (0.0, 0.0, -980.664978, a.density, 0.0001, 1.0, 0.6, 1.0, 1.0, a.drag, a.lift)
params = [
    'flareCone 0',            # not a skirt: no flare cap
    'dampRelative 0',         # damping against still air, not the carrier: the banner trails on a run
    'linVelScaleX 1', 'linVelScaleY 1', 'linVelScaleZ 1', 'angVelScale 1',   # the whole of the carrier's motion is felt
    'maxFeltAcc 6000', 'maxFeltAngAcc 20000',
    'maxDistScale 1', 'handCollision 0', 'tetherScale 1.04',
    'animDriveStiffness 0', 'damping 0.01', 'thickness 0.8',
    # slow-motion physics: gravity, air and the felt body forces at 20% stretch the swing from 0.6 s to 1.15 s
    # (owner 2026-11-30: weight, damping and jerk caps all left the 0.6 s rhythm a small banner has)
    'gravityScale 0.2', 'dragScale 0.2', 'liftScale 0.2', 'fictScale 0.2',
] + a.param
nbytes = skaio.write_ska(os.path.join(OUT, DIR + '/model.cloth'), dict(
    unit_cm=K, ref_bone=PELVIS, bone_names=[b['name'] for b in bones], refInv=refInv, pos=(P * K).astype(np.float32),
    tri=T.astype(np.uint32), maxDist=maxDist, animDrive=np.full(N, -1.0, np.float32), skinB=skB, skinW=skW,
    col_pos=col_P.astype(np.float32), col_tri=col_T.astype(np.uint32), col_skinB=col_B, col_skinW=col_W,
    capA=np.zeros(0, np.int32), capB=np.zeros(0, np.int32), capR=np.zeros(0, np.float64), config=config,
    skeleton='xen_flag', render_wrap=wrap, params='\n'.join(params) + '\n'))
skaio.read_ska(os.path.join(OUT, DIR + '/model.cloth'))

# ---------------------------------------------------------------- textures
rng = np.random.default_rng(20261129)
W, H = a.tex, a.tex // 2


def smooth_noise(h, w, cell, seed):
    r = np.random.default_rng(seed)
    g = r.random((h // cell + 2, w // cell + 2))
    im = Image.fromarray((g * 255).astype(np.uint8)).resize((w + 2 * cell, h + 2 * cell), Image.BICUBIC)
    return np.asarray(im, np.float32)[cell:cell + h, cell:cell + w] / 255.0


def weave(h, w, period):
    """plain weave height field: warp (vertical) and weft (horizontal) threads crossing over and under"""
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    px, py = x / period, y / period
    cx, cy = np.floor(px), np.floor(py)
    fx, fy = px - cx, py - cy
    warp = np.sin(np.pi * fx) ** 0.6                  # thread cross-sections
    weft = np.sin(np.pi * fy) ** 0.6
    over = ((cx + cy) % 2 == 0)
    bulge_w = np.sin(np.pi * fy)                      # a thread rises where it crosses over
    bulge_f = np.sin(np.pi * fx)
    hw = warp * (0.55 + 0.45 * np.where(over, bulge_w, 1 - bulge_w))
    hf = weft * (0.55 + 0.45 * np.where(over, 1 - bulge_f, bulge_f))
    return np.maximum(hw, hf), np.where(hw >= hf, 0, 1)


def to_normal(hf, strength):
    gy, gx = np.gradient(hf)
    n = np.stack([-gx * strength, gy * strength, np.ones_like(hf)], -1)     # +Y up (OpenGL)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return Image.fromarray(((n * 0.5 + 0.5) * 255).round().clip(0, 255).astype(np.uint8))


TEAM = {k: tuple(c * a.dye for c in v) for k, v in {'red': (0.30, 0.020, 0.024), 'blue': (0.018, 0.045, 0.25)}.items()}   # linear albedo, dyed polyester
TRIM = tuple(c * a.dye for c in (0.58, 0.52, 0.40))                      # undyed cream thread

v, u = np.mgrid[0:H, 0:W].astype(np.float32)
U, V = u / W, v / H
blot = smooth_noise(H, W, 48, 1) * 0.6 + smooth_noise(H, W, 9, 2) * 0.4   # dye unevenness
grain = rng.random((H, W)).astype(np.float32)
hem = (U > 0.985) | (V < 0.022) | (V > 0.978)                            # sewn hem on three sides
sleeve = U < 0.055                                                       # the doubled sleeve round the pole
stitch = (np.abs(U - 0.975) < 0.0018) | (np.abs(V - 0.03) < 0.0035) | (np.abs(V - 0.97) < 0.0035) | (np.abs(U - 0.06) < 0.0018)
stitch &= (np.floor(u / 5 + v / 5) % 2 == 0)
# device: a lozenge outline round a small solid lozenge (a generic heraldic shape, no faction's or brand's mark)
cx, cy, aspect = 0.45, 0.5, a.length / a.height
dx, dy = (U - cx) * aspect, (V - cy)
lz = np.abs(dx) / 0.42 + np.abs(dy) / 0.34          # 1 on the outline's centre line
device = (np.abs(lz - 1.0) < 0.10) | (lz < 0.38)
for team, col in TEAM.items():
    c = np.array(col, np.float32)[None, None, :] * (0.88 + 0.22 * blot[..., None]) * (0.96 + 0.08 * grain[..., None])
    c = np.where(sleeve[..., None], c * 0.82, c)
    c = np.where(hem[..., None], c * 0.78, c)
    c = np.where(device[..., None], np.array(TRIM, np.float32) * (0.9 + 0.1 * blot[..., None]), c)
    c = np.where(stitch[..., None], np.array(TRIM, np.float32) * 0.8, c)
    srgb = np.clip(c, 0, 1) ** (1 / 2.2)
    Image.fromarray((srgb * 255).round().astype(np.uint8)).save(os.path.join(OUT, DIR, 'banner_%s.png' % team))
# banner normal: folds of the hem and sleeve seams (the weave is the detail map)
seam = np.zeros((H, W), np.float32)
seam += np.exp(-((U - 0.055) / 0.004) ** 2) * 1.0 + np.exp(-((U - 0.985) / 0.003) ** 2) * 0.8
seam += np.exp(-((V - 0.022) / 0.004) ** 2) * 0.8 + np.exp(-((V - 0.978) / 0.004) ** 2) * 0.8
seam += device * 0.25 + stitch * 0.4
seam += smooth_noise(H, W, 64, 3) * 0.3
to_normal(seam, 40.0).save(os.path.join(OUT, DIR, 'banner_n.png'))
# ORM: occlusion, roughness (matte fabric; the cream device a touch smoother), metal 0
orm = np.stack([np.where(hem | sleeve, 0.9, 1.0) * np.ones((H, W)),
                np.where(device, 0.78, 0.9) - 0.04 * blot, np.zeros((H, W))], -1)
Image.fromarray((orm * 255).round().astype(np.uint8)).save(os.path.join(OUT, DIR, 'banner_orm.png'))
# tiling weave detail (256, period 16 px)
hw, _ = weave(256, 256, 16)
to_normal(hw, 6.0).save(os.path.join(OUT, DIR, 'weave_n.png'))
# pole: dark lacquered wood
PH, PW = 512, 64
pv_ = np.mgrid[0:PH, 0:PW][0].astype(np.float32)
streak = smooth_noise(PH, PW, 6, 4)
wood = np.array((0.11, 0.065, 0.035), np.float32) * (0.75 + 0.5 * streak[..., None])
Image.fromarray(((np.clip(wood, 0, 1) ** (1 / 2.2)) * 255).round().astype(np.uint8)).save(os.path.join(OUT, DIR, 'pole.png'))
porm = np.stack([np.ones((PH, PW)), 0.42 + 0.1 * streak, np.zeros((PH, PW))], -1)
Image.fromarray((porm * 255).round().astype(np.uint8)).save(os.path.join(OUT, DIR, 'pole_orm.png'))
Image.fromarray(np.full((16, 16, 3), (int(0.62 ** (1 / 2.2) * 255), int(0.47 ** (1 / 2.2) * 255), int(0.22 ** (1 / 2.2) * 255)), np.uint8)).save(os.path.join(OUT, DIR, 'brass.png'))
Image.fromarray(np.full((16, 16, 3), (255, 90, 255), np.uint8)).save(os.path.join(OUT, DIR, 'brass_orm.png'))   # occl 1, rough 0.35, metal 1

def SHEEN(col):
    # fabric sheen: a soft rim in the dye's own hue (a pale sheen colour reads white at grazing angles)
    if a.sheen <= 0:
        return ''
    c = np.array(col) / max(col) * a.sheen
    return '\t\tsheen %.3f %.3f %.3f 0.7\n' % tuple(c)


# ---------------------------------------------------------------- shaders and skins (lit like any model; no glow, no additive stage)
SH = """// make_flag.py: the movie's cloth flag (lit, no glow)
%(d)s/banner_red
{
	{
		map %(d)s/banner_red
		normalMap %(d)s/banner_n
		ormMap %(d)s/banner_orm
		detailNormalMap %(d)s/weave_n 22 0.35
%(sheen_red)s		rgbGen lightingDiffuse
	}
}

%(d)s/banner_blue
{
	{
		map %(d)s/banner_blue
		normalMap %(d)s/banner_n
		ormMap %(d)s/banner_orm
		detailNormalMap %(d)s/weave_n 22 0.35
%(sheen_blue)s		rgbGen lightingDiffuse
	}
}

%(d)s/banner
{
	{
		map %(d)s/banner_red
		normalMap %(d)s/banner_n
		ormMap %(d)s/banner_orm
		rgbGen lightingDiffuse
	}
}

%(d)s/pole
{
	{
		map %(d)s/pole
		ormMap %(d)s/pole_orm
		rgbGen lightingDiffuse
	}
}

%(d)s/brass
{
	{
		map %(d)s/brass
		ormMap %(d)s/brass_orm
		rgbGen lightingDiffuse
	}
}
""" % dict(d=DIR, sheen_red=SHEEN(TEAM['red']), sheen_blue=SHEEN(TEAM['blue']))
if a.alpha < 1.0:   # see-through banner and pole, blended in the lit material pass (owner 2026-11-30: 50%)
    SH = SH.replace('\t\trgbGen lightingDiffuse\n', '\t\trgbGen lightingDiffuse\n\t\tblendFunc GL_SRC_ALPHA GL_ONE_MINUS_SRC_ALPHA\n'
                    '\t\talphaGen const %.3f\n\t\tdepthWrite\n' % a.alpha)
open(os.path.join(OUT, 'shaders', 'xen_flag.shader'), 'w', newline='\r\n').write(SH)
for team in TEAM:
    open(os.path.join(OUT, DIR, 'model_%s.skin' % team), 'w', newline='\r\n').write(
        'banner_f,%(d)s/banner_%(t)s\nbanner_b,%(d)s/banner_%(t)s\npole,%(d)s/pole\nfinial,%(d)s/brass\n' % dict(d=DIR, t=team))

if a.pk3:
    with zipfile.ZipFile(a.pk3, 'w', zipfile.ZIP_STORED) as z:
        for root, _, files in os.walk(OUT):
            for f in sorted(files):
                full = os.path.join(root, f)
                z.write(full, os.path.relpath(full, OUT).replace('\\', '/'))
print('flag: %d particles, %d tris, %d collider verts, cloth %d bytes, banner %.0fx%.0f u, pole %.0f u'
      % (N, len(T), len(col_P), nbytes, a.length, a.height, a.pole))
