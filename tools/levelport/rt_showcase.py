"""rt_showcase.py -- the ray-traced lighting showcase map (docs/renderer-raytracing.md, section 10): a levelport glTF
with both layers (render nodes for gltf2scene.py, collision, spawns) and its scene environment.

    python tools/levelport/rt_showcase.py --out <dir>           # writes <dir>/rt_showcase.glb and rt_showcase.xenv

then (docs/guide/levelport.md, section C):

    Q3MAP2=<xenjk3 q3map2.exe> XENJK_GAMEDATA=<jka-base> python tools/levelport/gltf2map.py <dir>/rt_showcase.glb \
        rt_showcase --out <bsp build> --no-render --sky yavin --sun "1 0.95 0.88 300 70 52" --light fast --vis none
    python tools/levelport/gltf2scene.py <dir>/rt_showcase.glb rt_showcase --out <scene build> --env <dir>/rt_showcase.xenv

Contents (Quake units, 37.5 a metre, z up):
- A Cornell box room, interior x -224..224, y 0..448, z 0..320 (12 x 12 x 8.5 m): white floor, ceiling and back wall,
  red left wall, green right wall, a doorway in the front wall (y = 0, facing away from the sun), an emissive ceiling
  panel with a shadow-casting scene light under it. Inside: a mirror sphere, a gold sphere, a rough aluminium sphere,
  a glossy blue dielectric sphere, a matte white sphere and a tall white box.
- East of it, under the sun: a polished tiled floor, a shallow water pool (an `lp_water` surface over a tiled basin
  and a swim volume), stone and chrome pillars, a copper sphere and a chrome sphere at the water's edge.
- South of the box, four bays (BAYS: rooms open to the south, lit from inside, one example each): a roughness and
  metal ladder (a red dielectric row and a gold row at roughness 0 .. 1 before a checker wall), a mirror corridor (two
  facing mirrors: reflections of reflections), area light shapes (a tube, a big and a small panel, no point light, soft
  shadows from three blockers) and a Cornell box lit by its emissive panel alone.
- North of the box, two more (NBAYS, open-air or closed, toward the sun): a closed room the sun enters by a north
  doorway and window (its light on the floor, the rest of the room lit by the bounce) and an open-air pergola of
  alpha-tested leaf cards (dappled sun shadows: cutouts in the trace), and a glass and water room (an indoor pool,
  thin glass panes, a thick glass sphere and block: refraction).
- Spawns facing the box and the outdoor area; the check cameras are in CAMERAS (setviewpos x y z yaw, pitch).
"""
import argparse
import io
import json
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gltfio  # noqa: E402

UPM = 37.5
PT = np.array([[1, 0, 0], [0, 0, 1], [0, -1, 0]], float)   # Quake axes -> glTF axes (the inverse of levelport's P)

CAMERAS = {    # (rt_check.py --view: setviewpos x y z yaw drops to the floor, the view about 78 units on along the yaw)
    'box': '0 -200 24 90',          # just outside the doorway, at the spheres
    'box_in': '0 -40 24 90',        # inside, by the door
    'outdoor': '760 -160 24 75',    # the pool, the pillars, the chrome and copper spheres
    # the bays south of the box (BAYS below), each seen from its open south side (the view lands about 80 units on, just inside), looking north
    'ladder': '-656 -880 24 90',    # roughness / metal ladder
    'mirrors': '-136 -880 24 90',   # the mirror corridor
    'area': '424 -880 24 90',       # area light shapes, soft shadows (no point light)
    'cornell_e': '984 -880 24 90',  # a Cornell box lit by its emissive panel alone
    # north of the box (NBAYS), from their south side looking north
    'sunroom': '-656 480 24 90',    # the sun through a doorway and a window into a closed room: the bounce
    'foliage': '-136 480 24 90',    # a pergola of alpha-tested leaf cards: dappled sun shadows
    'glass': '334 480 24 90',       # an indoor pool, a clear and a red glass pane under a lamp
    'glass_lens': '334 430 24 90',  # the same bay from further back: the thick glass sphere and block (refraction)
    'mirror1': '1824 520 24 90',    # one flat mirror on a closed room's back wall; things behind the camera in it
}

# the bays (docs/renderer-raytracing.md section 11, examples): rooms 448 wide, 384 deep, 256 high, open to the south
# (the sun comes from the north-east and stays out), their floors white; x of each one's west wall
BAYS = {'ladder': -880, 'mirrors': -360, 'area': 200, 'cornell_e': 760}
BAY_Y0, BAY_Y1, BAY_Z = -800, -416, 256
LADDER_ROUGH = (0.0, 0.05, 0.15, 0.3, 0.5, 0.75, 1.0)
# north of the box, two more (docs/renderer-raytracing.md 11.9), seen from the south looking north (toward the sun):
# a closed room the sun enters by a north doorway and window, and an open-air pergola of alpha-tested leaf cards; x of
# each one's west side, the same 448 x 384 footprint
NBAYS = {'sunroom': -880, 'foliage': -360, 'glass': 110}
NBAY_Y0, NBAY_Y1 = 560, 944
MIRROR1_X = 1600  # the single-mirror room (build_mirror1): x of its west wall, east of the pool

# name: (linear base colour, roughness, metal)
MATS = {
    'cb_white': ((0.73, 0.73, 0.73), 0.95, 0.0),
    'cb_red': ((0.63, 0.065, 0.05), 0.95, 0.0),
    'cb_green': ((0.14, 0.45, 0.091), 0.95, 0.0),
    'cb_outer': ((0.45, 0.43, 0.40), 0.85, 0.0),
    'sph_mirror': ((0.95, 0.95, 0.95), 0.02, 1.0),
    'sph_gold': ((1.0, 0.71, 0.29), 0.15, 1.0),
    'sph_alu_rough': ((0.91, 0.92, 0.92), 0.45, 1.0),
    'sph_blue_gloss': ((0.05, 0.12, 0.55), 0.08, 0.0),
    'sph_matte': ((0.80, 0.80, 0.80), 1.0, 0.0),
    'sph_copper': ((0.95, 0.64, 0.54), 0.25, 1.0),
    'chrome': ((0.95, 0.95, 0.95), 0.05, 1.0),
    'stone': ((0.55, 0.52, 0.47), 0.8, 0.0),
    'ground': ((0.32, 0.30, 0.27), 0.9, 0.0),
}


def q2g(p):
    """Quake units -> glTF metres"""
    return (np.asarray(p, float) @ PT.T) / UPM


def q2g_n(n):
    return np.asarray(n, float) @ PT.T


def png(arr):
    b = io.BytesIO()
    Image.fromarray(arr).save(b, 'PNG')
    return b.getvalue()


def tiles_png(c0, c1, n=8, size=256, grout=(40, 40, 40), gw=2):
    """an n x n tile pattern alternating c0 and c1 (sRGB 0-255) with grout lines"""
    t = np.zeros((size, size, 3), np.uint8)
    s = size // n
    for j in range(n):
        for i in range(n):
            t[j * s:(j + 1) * s, i * s:(i + 1) * s] = c0 if (i + j) % 2 == 0 else c1
    for k in range(n):
        t[k * s:k * s + gw, :] = grout
        t[:, k * s:k * s + gw] = grout
    return png(t)


def ripple_normal(size=256):
    """a tiling ripple normal map (OpenGL convention): a few crossing sine waves"""
    y, x = np.mgrid[0:size, 0:size] / size * 2 * math.pi
    dx = np.zeros((size, size))
    dy = np.zeros_like(dx)
    for (kx, ky, a) in ((3, 1, 1.0), (-2, 4, 0.7), (5, -3, 0.4), (1, 7, 0.3), (-7, -2, 0.25)):
        ph = kx * x + ky * y
        dx += a * kx * np.cos(ph)
        dy += a * ky * np.cos(ph)
    s = 0.03
    n = np.dstack([-dx * s, -dy * s, np.ones_like(dx)])
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return png(((n + 1) * 127.5).astype(np.uint8))


def leaves_png(size=256, n=70, seed=7):
    """a cluster of leaves on clear (RGBA, alpha 0 or 255: an alpha-tested cutout): n pointed ellipses, greens"""
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:size, 0:size] + 0.5
    rgba = np.zeros((size, size, 4), np.uint8)
    for _ in range(n):
        cx, cy = rng.uniform(0.12, 0.88, 2) * size
        ang = rng.uniform(0, math.pi)
        ln, wd = rng.uniform(0.07, 0.13) * size, rng.uniform(0.025, 0.045) * size
        u = (x - cx) * math.cos(ang) + (y - cy) * math.sin(ang)
        v = -(x - cx) * math.sin(ang) + (y - cy) * math.cos(ang)
        t = np.clip(np.abs(u) / ln, 0, 1)
        inside = (np.abs(u) < ln) & (np.abs(v) < wd * (1 - t * t))     # a leaf: narrow at both tips
        g = rng.uniform(0.75, 1.15)
        c = np.array([62 * g, 118 * g, 38 * g * rng.uniform(0.8, 1.2)])
        shade = 0.85 + 0.15 * np.cos(v / wd * 1.5)       # (a little relief across the leaf)
        rgba[inside, :3] = np.clip(c[None, :] * shade[inside][:, None], 0, 255).astype(np.uint8)
        rgba[inside, 3] = 255
    return png(rgba)


# ------------------------------------------------------------------ geometry (Quake units, z up)

def box_geom(lo, hi, uv_scale=1 / 128.0):
    """an axis-aligned box: 6 faces, flat normals, world-planar uvs; outward faces counter-clockwise"""
    lo, hi = np.asarray(lo, float), np.asarray(hi, float)
    P, N, U, T = [], [], [], []
    faces = (  # (normal, axis u, axis v, fixed axis, fixed value)
        ((1, 0, 0), 1, 2, 0, hi[0]), ((-1, 0, 0), 1, 2, 0, lo[0]),
        ((0, 1, 0), 0, 2, 1, hi[1]), ((0, -1, 0), 0, 2, 1, lo[1]),
        ((0, 0, 1), 0, 1, 2, hi[2]), ((0, 0, -1), 0, 1, 2, lo[2]))
    for n, a, b, c, v in faces:
        base = len(P)
        for (ua, ub) in ((lo[a], lo[b]), (hi[a], lo[b]), (hi[a], hi[b]), (lo[a], hi[b])):
            p = np.zeros(3)
            p[a], p[b], p[c] = ua, ub, v
            P.append(p)
            N.append(n)
            U.append((ua * uv_scale, -ub * uv_scale))
        tri = [(0, 1, 2), (0, 2, 3)]
        # counter-clockwise seen from outside: check against the normal
        e = np.cross(P[base + 1] - P[base], P[base + 2] - P[base])
        if np.dot(e, n) < 0:
            tri = [(0, 2, 1), (0, 3, 2)]
        T += [(base + i, base + j, base + k) for i, j, k in tri]
    return np.array(P), np.array(N, float), np.array(U), np.array(T)


def quad_geom(corners, n, uv):
    P = np.asarray(corners, float)
    tri = [(0, 1, 2), (0, 2, 3)]
    if np.dot(np.cross(P[1] - P[0], P[2] - P[0]), n) < 0:
        tri = [(0, 2, 1), (0, 3, 2)]
    return P, np.tile(np.asarray(n, float), (4, 1)), np.asarray(uv, float), np.array(tri)


def sphere_geom(c, r, seg=96, rings=48):
    """a UV sphere: smooth normals (the mirror shows its facets otherwise)"""
    P, N, U = [], [], []
    for j in range(rings + 1):
        th = math.pi * j / rings
        for i in range(seg + 1):
            ph = 2 * math.pi * i / seg
            n = (math.sin(th) * math.cos(ph), math.sin(th) * math.sin(ph), math.cos(th))
            N.append(n)
            P.append(np.asarray(c, float) + r * np.asarray(n))
            U.append((i / seg * 4, j / rings * 2))
    T = []
    for j in range(rings):
        for i in range(seg):
            a, b = j * (seg + 1) + i, j * (seg + 1) + i + 1
            cc, d = a + seg + 1, b + seg + 1
            if j:
                T.append((a, cc, b))
            if j < rings - 1:
                T.append((b, cc, d))
    P, N, T = np.array(P), np.array(N), np.array(T)
    # outward counter-clockwise
    t0 = T[len(T) // 2]
    if np.dot(np.cross(P[t0[1]] - P[t0[0]], P[t0[2]] - P[t0[0]]), N[t0[0]]) < 0:
        T = T[:, ::-1]
    return P, N, np.array(U), T


def rotz(P, c, deg):
    a = math.radians(deg)
    R = np.array([[math.cos(a), -math.sin(a), 0], [math.sin(a), math.cos(a), 0], [0, 0, 1]])
    return (np.asarray(P) - c) @ R.T + c, R


class Level:
    def __init__(self):
        self.w = gltfio.Writer()
        self.mat = {}
        self.lights = []

    def material(self, name, rgb=None, rough=1.0, metal=0.0, image=None, emissive=None, strength=1.0, extras=None,
                 alpha=None, double_sided=False):
        if name in self.mat:
            return self.mat[name]
        w = self.w
        i = w.material(name, image, 'image/png', extras=extras, alpha=alpha, double_sided=double_sided)
        m = w.doc['materials'][i]
        pbr = m['pbrMetallicRoughness']
        if rgb is not None:
            pbr['baseColorFactor'] = [float(c) for c in rgb] + [1.0]
        pbr['roughnessFactor'] = float(rough)
        pbr['metallicFactor'] = float(metal)
        if emissive is not None:    # (gltf2scene makes the emissive kind only from an emissive texture)
            m['emissiveTexture'] = {'index': w.texture(png(np.full((4, 4, 3), 255, np.uint8)), 'image/png', name + '_e')}
            m['emissiveFactor'] = [float(c) for c in emissive]
            m.setdefault('extensions', {})['KHR_materials_emissive_strength'] = {'emissiveStrength': float(strength)}
            w.doc.setdefault('extensionsUsed', [])
            if 'KHR_materials_emissive_strength' not in w.doc['extensionsUsed']:
                w.doc['extensionsUsed'].append('KHR_materials_emissive_strength')
        self.mat[name] = i
        return i

    def vertexlit(self, i):
        """a copy of material i marked lp_vertexlit (gltf2map: vertex-lit in the BSP build; the render scene ignores the
        mark): spheres, whose per-triangle lightmap patches bake as blotches"""
        import copy
        name = self.w.doc['materials'][i]['name'] + '_v'
        if name not in self.mat:
            m = copy.deepcopy(self.w.doc['materials'][i])
            m['name'] = name
            m.setdefault('extras', {})['lp_vertexlit'] = True
            self.w.doc['materials'].append(m)
            self.mat[name] = len(self.w.doc['materials']) - 1
        return self.mat[name]

    def render(self, name, geom, mat):
        P, N, U, T = geom
        mesh = self.w.mesh(name, [dict(position=q2g(P).astype(np.float32), normal=q2g_n(N).astype(np.float32),
                                       uv=np.asarray(U, np.float32), indices=np.asarray(T, np.uint32), material=mat)])
        self.w.node(name, mesh=mesh)

    def collide(self, name, geom, contents=('solid', 'detail')):
        P, _, _, T = geom
        mesh = self.w.mesh(name + '_col', [dict(position=q2g(P).astype(np.float32), indices=np.asarray(T, np.uint32))])
        self.w.node(name + '_col', mesh=mesh, extras={'lp': 'collision', 'contents': list(contents)})

    def solid(self, name, geom, mat, collide=True):
        self.render(name, geom, mat)
        if collide:
            self.collide(name, geom)

    def light(self, name, pos, rgb, intensity, rng_m, shadow=True):
        d = self.w.doc
        ext = d.setdefault('extensions', {}).setdefault('KHR_lights_punctual', {'lights': []})
        if 'KHR_lights_punctual' not in d.setdefault('extensionsUsed', []):
            d['extensionsUsed'].append('KHR_lights_punctual')
        ext['lights'].append({'type': 'point', 'color': [float(c) for c in rgb], 'intensity': float(intensity),
                              'range': float(rng_m)})
        n = self.w.node(name, translation=q2g(pos), extras={'lp_shadow': True} if shadow else None)
        d['nodes'][n]['extensions'] = {'KHR_lights_punctual': {'light': len(ext['lights']) - 1}}

    def spawn(self, name, pos, yaw):
        self.w.node(name, translation=q2g(pos), extras={'lp': 'entity', 'classname': 'info_player_deathmatch',
                                                        'angle': '%d' % yaw})


def bay_shell(L, name, x0, wall, floor, ceiling=None):
    """a bay's floor, west, east and north walls and roof (open to the south); the interior x0 .. x0 + 448"""
    x1, T = x0 + 448, 16
    L.solid(name + '_floor', box_geom((x0, BAY_Y0, 0), (x1, BAY_Y1, 1)), floor)
    L.solid(name + '_west', box_geom((x0 - T, BAY_Y0, 0), (x0, BAY_Y1 + T, BAY_Z)), wall)
    L.solid(name + '_east', box_geom((x1, BAY_Y0, 0), (x1 + T, BAY_Y1 + T, BAY_Z)), wall)
    L.solid(name + '_north', box_geom((x0, BAY_Y1, 0), (x1, BAY_Y1 + T, BAY_Z)), wall)
    L.solid(name + '_roof', box_geom((x0 - T, BAY_Y0, BAY_Z), (x1 + T, BAY_Y1 + T, BAY_Z + T)), ceiling if ceiling is not None else wall)


def sphere(L, name, c, r, mat):
    mat = L.vertexlit(mat)
    L.render(name, sphere_geom(c, r), mat)
    L.collide(name, box_geom(np.subtract(c, r * 0.8), np.add(c, r * 0.8)))


def build_bays(L, m):
    """the examples' bays (BAYS)"""
    panel = L.material('bay_panel', rgb=(1, 1, 1), rough=1.0, emissive=(1.0, 0.92, 0.82), strength=3.0)
    # 1. the roughness and metal ladder: a red dielectric row in front, a gold row behind on a plinth, before a checker
    x0 = BAYS['ladder']
    checker = L.material('bay_checker', image=tiles_png((230, 230, 230), (30, 30, 30), n=8, grout=(30, 30, 30), gw=0),
                         rough=0.9)
    bay_shell(L, 'ladder', x0, m['cb_white'], m['cb_white'])
    L.solid('ladder_backdrop', box_geom((x0, BAY_Y1 - 8, 0), (x0 + 448, BAY_Y1, BAY_Z), uv_scale=1 / 64.0), checker)
    L.solid('ladder_plinth', box_geom((x0 + 24, -530, 0), (x0 + 424, -470, 40)), m['cb_white'])
    for k, r in enumerate(LADDER_ROUGH):
        x = x0 + 68 + 52 * k
        red = L.material('ladder_red%d' % k, rgb=(0.55, 0.06, 0.05), rough=r, metal=0.0)
        gold = L.material('ladder_gold%d' % k, rgb=(1.0, 0.71, 0.29), rough=r, metal=1.0)
        sphere(L, 'ladder_red%d' % k, (x, -600, 20), 20, red)
        sphere(L, 'ladder_gold%d' % k, (x, -500, 60), 20, gold)
    L.solid('ladder_panel', box_geom((x0 + 64, -720, BAY_Z - 2), (x0 + 384, -680, BAY_Z)), panel, collide=False)
    L.light('ladder_light', (x0 + 224, -700, BAY_Z - 24), (1.0, 0.92, 0.82), 120.0, 16.0)
    # 2. the mirror corridor: two facing mirror walls, a red sphere and a blue box between, a lit strip at the end
    x0 = BAYS['mirrors']
    mirror = L.material('bay_mirror', rgb=(0.95, 0.95, 0.95), rough=0.0, metal=1.0, extras={'lp_mirror': 0.95})
    bay_shell(L, 'mirrors', x0, m['cb_white'], m['cb_white'])
    L.solid('mirrors_w', box_geom((x0 + 88, -760, 0), (x0 + 96, BAY_Y1, 200)), mirror)
    # (one material a mirror plane: q3map2's -meta must not merge two mirrors' faces into one draw surface, whose
    # first triangle would set the mirror plane for both)
    mirror_e = L.material('bay_mirror_e', rgb=(0.95, 0.95, 0.95), rough=0.0, metal=1.0, extras={'lp_mirror': 0.95})
    L.solid('mirrors_e', box_geom((x0 + 352, -760, 0), (x0 + 360, BAY_Y1, 200)), mirror_e)
    # the BSP build's raster mirrors (gltf2map lp_mirror: idTech3 portal surfaces) need an entity on each plane
    for nm, x in (('w', x0 + 96), ('e', x0 + 352)):
        L.w.node('mirrors_portal_' + nm, translation=q2g((x, (-760 + BAY_Y1) / 2, 100)),
                 extras={'lp': 'entity', 'classname': 'misc_portal_surface'})
    sphere(L, 'mirrors_red', (x0 + 180, -560, 32), 32, m['cb_red'])
    L.solid('mirrors_blue', box_geom((x0 + 250, -500, 0), (x0 + 300, -450, 80)), L.material('bay_blue', rgb=(0.06, 0.12, 0.6), rough=0.4))
    L.solid('mirrors_strip', box_geom((x0 + 120, BAY_Y1 - 4, 120), (x0 + 328, BAY_Y1, 136)), panel, collide=False)
    L.light('mirrors_light', (x0 + 224, -600, BAY_Z - 24), (1.0, 0.92, 0.82), 80.0, 14.0)
    # 3. area light shapes, no point light: a tall tube, a big panel high on the back wall, a small bright square on
    # the ceiling; a pillar, a sphere and a low box casting soft shadows on the white floor
    x0 = BAYS['area']
    dark = L.material('bay_dark', rgb=(0.18, 0.18, 0.18), rough=0.9)
    bay_shell(L, 'area', x0, m['cb_white'], m['cb_white'], ceiling=dark)
    L.solid('area_tube', box_geom((x0 + 40, -520, 8), (x0 + 50, -510, 200)),
            L.material('bay_tube', rgb=(1, 1, 1), emissive=(0.7, 0.85, 1.0), strength=6.0), collide=False)
    L.solid('area_big', box_geom((x0 + 240, BAY_Y1 - 4, 120), (x0 + 400, BAY_Y1, 220)),
            L.material('bay_big', rgb=(1, 1, 1), emissive=(1.0, 0.85, 0.65), strength=2.0), collide=False)
    L.solid('area_small', box_geom((x0 + 180, -620, BAY_Z - 2), (x0 + 204, -596, BAY_Z)),
            L.material('bay_small', rgb=(1, 1, 1), emissive=(1.0, 0.95, 0.9), strength=40.0), collide=False)
    L.solid('area_pillar', box_geom((x0 + 110, -560, 0), (x0 + 134, -536, 160)), m['cb_white'])
    sphere(L, 'area_sphere', (x0 + 210, -620, 30), 30, m['sph_matte'])
    L.solid('area_box', box_geom((x0 + 300, -540, 0), (x0 + 360, -480, 48)), m['cb_white'])
    # 4. a Cornell box lit by its emissive panel alone (red west wall, green east, a matte sphere, a tall box)
    x0 = BAYS['cornell_e']
    bay_shell(L, 'cornell_e', x0, m['cb_white'], m['cb_white'])
    L.solid('cornell_e_red', box_geom((x0, BAY_Y0, 0), (x0 + 4, BAY_Y1, BAY_Z)), m['cb_red'])
    L.solid('cornell_e_green', box_geom((x0 + 444, BAY_Y0, 0), (x0 + 448, BAY_Y1, BAY_Z)), m['cb_green'])
    L.solid('cornell_e_panel', box_geom((x0 + 160, -640, BAY_Z - 2), (x0 + 288, -540, BAY_Z)), panel, collide=False)
    sphere(L, 'cornell_e_sphere', (x0 + 290, -620, 44), 44, m['sph_matte'])
    P, N, U, Tt = box_geom((x0 + 100, -560, 1), (x0 + 180, -480, 160))
    c = np.array([x0 + 140, -520, 0.0])
    P, R = rotz(P, c, -16)
    L.render('cornell_e_tall', (P, N @ R.T, U, Tt), m['cb_white'])
    L.collide('cornell_e_tall', (P, N @ R.T, U, Tt))


def build_mirror1(L, m):
    """one flat mirror on the back (north) wall of a closed room, open to the south: the fair case for a raster planar
    mirror (one reflection level is all it needs); a red sphere and a blue box before it, a green pillar and an orange
    sphere behind the camera, outside the room (only the mirror shows them)"""
    x0, y0, y1, Z, T = MIRROR1_X, NBAY_Y0, NBAY_Y1, BAY_Z, 16
    x1, w = x0 + 448, m['cb_white']
    L.solid('mirror1_floor', box_geom((x0, y0, 0), (x1, y1, 1)), w)
    L.solid('mirror1_west', box_geom((x0 - T, y0, 0), (x0, y1 + T, Z)), w)
    L.solid('mirror1_east', box_geom((x1, y0, 0), (x1 + T, y1 + T, Z)), w)
    L.solid('mirror1_north', box_geom((x0, y1, 0), (x1, y1 + T, Z)), w)
    L.solid('mirror1_roof', box_geom((x0 - T, y0, Z), (x1 + T, y1 + T, Z + T)), w)
    mirror = L.material('bay_mirror1', rgb=(0.95, 0.95, 0.95), rough=0.0, metal=1.0, extras={'lp_mirror': 0.95})
    L.solid('mirror1_glass', box_geom((x0 + 64, y1 - 6, 16), (x0 + 384, y1, 216)), mirror)
    L.w.node('mirror1_portal', translation=q2g((x0 + 224, y1 - 6, 104)),
             extras={'lp': 'entity', 'classname': 'misc_portal_surface'})
    sphere(L, 'mirror1_red', (x0 + 140, 760, 32), 32, m['cb_red'])
    L.solid('mirror1_blue', box_geom((x0 + 270, 700, 0), (x0 + 320, 750, 80)), L.material('bay_blue', rgb=(0.06, 0.12, 0.6), rough=0.4))
    L.solid('mirror1_pillar', box_geom((x0 + 60, 532, 1), (x0 + 92, 556, 200)), m['cb_green'])
    sphere(L, 'mirror1_orange', (x0 + 380, 544, 14), 14, L.material('bay_orange', rgb=(0.9, 0.35, 0.05), rough=0.5))
    panel = L.material('bay_panel', rgb=(1, 1, 1), rough=1.0, emissive=(1.0, 0.92, 0.82), strength=3.0)
    L.solid('mirror1_panel', box_geom((x0 + 144, 700, Z - 2), (x0 + 304, 800, Z)), panel, collide=False)
    L.light('mirror1_light', (x0 + 224, 760, Z - 24), (1.0, 0.92, 0.82), 80.0, 14.0)


def build_north_bays(L, m):
    """the sun room, the foliage pergola and the glass and water room (NBAYS)"""
    T = 16
    # 1. the sun room: a closed room, its south wall a doorway (the camera's), the sun (from the north-north-east, 52
    # degrees up) entering by a north doorway and a high window: two lit patches on the floor, the rest of the room lit
    # by their bounce. A warm wooden floor, white walls, a matte sphere and a box in and beside the light
    x0, x1, y0, y1, Z = NBAYS['sunroom'], NBAYS['sunroom'] + 448, NBAY_Y0, NBAY_Y1, 256
    wood = L.material('nbay_wood', rgb=(0.42, 0.26, 0.14), rough=0.7)
    w = m['cb_white']
    L.solid('sunroom_floor', box_geom((x0, y0, 0), (x1, y1, 1)), wood)
    L.solid('sunroom_west', box_geom((x0 - T, y0 - T, 0), (x0, y1 + T, Z)), w)
    L.solid('sunroom_east', box_geom((x1, y0 - T, 0), (x1 + T, y1 + T, Z)), w)
    L.solid('sunroom_roof', box_geom((x0 - T, y0 - T, Z), (x1 + T, y1 + T, Z + T)), m['cb_outer'])
    # the south wall: a doorway 160 wide, 200 high, in the middle
    L.solid('sunroom_s_l', box_geom((x0, y0 - T, 0), (x0 + 144, y0, Z)), w)
    L.solid('sunroom_s_r', box_geom((x0 + 304, y0 - T, 0), (x1, y0, Z)), w)
    L.solid('sunroom_s_top', box_geom((x0 + 144, y0 - T, 200), (x0 + 304, y0, Z)), w)
    # the north wall: a doorway 128 wide (x0 + 240 .. 368, 192 high) and a window (x0 + 48 .. 160, z 112 .. 224)
    L.solid('sunroom_n_a', box_geom((x0, y1, 0), (x0 + 48, y1 + T, Z)), w)
    L.solid('sunroom_n_b', box_geom((x0 + 48, y1, 0), (x0 + 160, y1 + T, 112)), w)
    L.solid('sunroom_n_c', box_geom((x0 + 48, y1, 224), (x0 + 160, y1 + T, Z)), w)
    L.solid('sunroom_n_d', box_geom((x0 + 160, y1, 0), (x0 + 240, y1 + T, Z)), w)
    L.solid('sunroom_n_e', box_geom((x0 + 240, y1, 192), (x0 + 368, y1 + T, Z)), w)
    L.solid('sunroom_n_f', box_geom((x0 + 368, y1, 0), (x1, y1 + T, Z)), w)
    sphere(L, 'sunroom_sphere', (x0 + 300, y1 - 110, 36), 36, m['sph_matte'])
    L.solid('sunroom_box', box_geom((x0 + 60, y0 + 140, 0), (x0 + 140, y0 + 220, 72)), m['cb_red'])
    # 2. the pergola: open air, a pale floor, four posts and two beams, a canopy of crossed alpha-tested leaf cards
    # (double-sided cutouts) at 190 .. 240 and two bushes of vertical cards: their sun shadows are the leaves' shapes
    x0, x1 = NBAYS['foliage'], NBAYS['foliage'] + 448
    leaves = L.material('nbay_leaves', image=leaves_png(), rough=0.8, alpha='MASK', double_sided=True)
    stone = m['stone']
    L.solid('foliage_floor', box_geom((x0, y0, 0), (x1, y1, 1)), L.material('nbay_pale', rgb=(0.70, 0.68, 0.64), rough=0.9))
    for k, (px, py) in enumerate(((x0 + 64, y0 + 160), (x1 - 64, y0 + 160), (x0 + 64, y1 - 32), (x1 - 64, y1 - 32))):
        L.solid('foliage_post%d' % k, box_geom((px - 8, py - 8, 0), (px + 8, py + 8, 190)), stone)
    L.solid('foliage_beam0', box_geom((x0 + 48, y0 + 152, 190), (x1 - 48, y0 + 168, 202)), stone)
    L.solid('foliage_beam1', box_geom((x0 + 48, y1 - 40, 190), (x1 - 48, y1 - 24, 202)), stone)
    rng = np.random.default_rng(11)
    cards = []
    for k in range(26):     # the canopy: cards 96 square, tilted, over x0 + 64 .. x1 - 64, y0 + 160 .. y1 - 32
        c = np.array([rng.uniform(x0 + 80, x1 - 80), rng.uniform(y0 + 170, y1 - 50), rng.uniform(200, 236)])
        yaw, tilt = rng.uniform(0, math.pi), rng.uniform(-0.5, 0.5)
        a = np.array([math.cos(yaw), math.sin(yaw), 0.0]) * 48
        b = np.array([-math.sin(yaw) * math.cos(tilt), math.cos(yaw) * math.cos(tilt), math.sin(tilt)]) * 48
        cards.append((c, a, b))
    for k, (bx, by) in enumerate(((x0 + 120, y1 - 90), (x1 - 140, y0 + 250))):     # the bushes: 3 vertical cards each
        for j in range(3):
            yaw = j * math.pi / 3 + 0.3 * k
            cards.append((np.array([bx, by, 46.0]), np.array([math.cos(yaw), math.sin(yaw), 0.0]) * 50,
                          np.array([0.0, 0.0, 46.0])))
    P, N, U, Tt = [], [], [], []
    for c, a, b in cards:
        n = np.cross(a, b)
        n /= np.linalg.norm(n)
        base = len(P)
        P += [c - a - b, c + a - b, c + a + b, c - a + b]
        N += [n] * 4
        U += [(0, 1), (1, 1), (1, 0), (0, 0)]
        Tt += [base, base + 1, base + 2, base, base + 2, base + 3]
    L.render('foliage_cards', (np.array(P), np.array(N), np.array(U, float), np.array(Tt).reshape(-1, 3)), leaves)
    # 3. glass and water indoors: a room open to the south (bay_shell), lit by a ceiling panel and a lamp under it. A
    # raised pool (water over a tiled basin) with a gold and a red sphere at its far edge; a clear glass pane standing
    # before a matte sphere and a green box; a red glass pane before the north wall with a lamp of its own (does its light come through tinted)
    x0, x1 = NBAYS['glass'], NBAYS['glass'] + 448
    Z = 256
    L.solid('glass_floor', box_geom((x0, y0, 0), (x1, y1, 1)), m['cb_white'])
    L.solid('glass_west', box_geom((x0 - T, y0, 0), (x0, y1 + T, Z)), w)
    L.solid('glass_east', box_geom((x1, y0, 0), (x1 + T, y1 + T, Z)), w)
    L.solid('glass_north', box_geom((x0, y1, 0), (x1, y1 + T, Z)), w)
    L.solid('glass_roof', box_geom((x0 - T, y0, Z), (x1 + T, y1 + T, Z + T)), w)
    L.solid('glass_panel', box_geom((x0 + 144, 720, Z - 2), (x0 + 304, 800, Z)), m['panel'], collide=False)
    L.light('glass_light', (x0 + 224, 760, Z - 24), (1.0, 0.92, 0.82), 140.0, 16.0)
    tile = L.material('nbay_pool_tile', image=tiles_png((60, 140, 170), (40, 110, 150), n=8, grout=(220, 220, 220)), rough=0.3)
    px0, px1, py0, py1, ph = x0 + 32, x0 + 208, y0 + 80, y1 - 40, 36
    L.solid('glass_pool_floor', box_geom((px0, py0, 1), (px1, py1, 4)), tile)
    for k, (lo, hi) in enumerate((((px0, py0, 1), (px1, py0 + 8, ph)), ((px0, py1 - 8, 1), (px1, py1, ph)),
                                  ((px0, py0, 1), (px0 + 8, py1, ph)), ((px1 - 8, py0, 1), (px1, py1, ph)))):
        L.solid('glass_pool_wall%d' % k, box_geom(lo, hi, uv_scale=1 / 64.0), tile)
    L.render('glass_water', quad_geom([(px0, py0, ph - 6), (px1, py0, ph - 6), (px1, py1, ph - 6), (px0, py1, ph - 6)],
                                      (0, 0, 1), [(0, 0), (3, 0), (3, 3), (0, 3)]), m['water'])
    L.collide('glass_pool_volume', box_geom((px0 + 8, py0 + 8, 4), (px1 - 8, py1 - 8, ph - 6)), contents=('water',))
    sphere(L, 'glass_gold', (px0 + 60, py1 + 30, 28), 28, m['sph_gold'])
    sphere(L, 'glass_red', (px1 - 50, py1 + 24, 22), 22, m['cb_red'])
    clear = L.material('nbay_glass', image=png(np.tile(np.array([225, 238, 245, 56], np.uint8), (4, 4, 1))), rough=0.02,
                       alpha='BLEND', double_sided=True)
    red = L.material('nbay_glass_red', image=png(np.tile(np.array([220, 40, 36, 120], np.uint8), (4, 4, 1))), rough=0.02,
                     alpha='BLEND', double_sided=True)
    L.render('glass_pane', quad_geom([(x0 + 248, 700, 1), (x0 + 424, 700, 1), (x0 + 424, 700, 180), (x0 + 248, 700, 180)],
                                     (0, -1, 0), [(0, 1), (1, 1), (1, 0), (0, 0)]), clear)
    sphere(L, 'glass_matte', (x0 + 300, 790, 34), 34, m['sph_matte'])
    L.solid('glass_box', box_geom((x0 + 360, 760, 0), (x0 + 410, 810, 70)), m['cb_green'])
    # a red glass pane (render only) between a small lamp of its own and the north wall: the wall behind it lit through
    # it (r_rtGlass: a red square on the wall, above the sphere and the box)
    L.render('glass_pane_red', quad_geom([(x0 + 250, 900, 110), (x0 + 330, 900, 110), (x0 + 330, 900, 190), (x0 + 250, 900, 190)],
                                         (0, -1, 0), [(0, 1), (1, 1), (1, 0), (0, 0)]), red)
    L.light('glass_lamp2', (x0 + 290, 866, 150), (1.0, 0.95, 0.9), 220.0, 8.0)
    # thick glass (r_rtRefract, docs/renderer-raytracing.md 11.12; render only): a clear glass sphere before the clear pane
    # (the matte sphere, the green box and the north wall seen upside down through it) and a clear glass block turned 30
    # degrees at the pool's near edge (the pool and the gold sphere offset through its faces). Closed surfaces, faintly
    # tinted, mostly transparent: the raster draws their surface (alpha about 0.1), the trace bends what is behind
    thick = L.material('nbay_glass_thick', image=png(np.tile(np.array([236, 244, 250, 26], np.uint8), (4, 4, 1))), rough=0.02,
                       alpha='BLEND')
    L.render('glass_lens', sphere_geom((x0 + 268, 650, 34), 32), thick)
    P, N, U, Tt = box_geom((x0 + 112, 596, 1), (x0 + 152, 636, 65))
    c = np.array([x0 + 132, 616, 0.0])
    P, R = rotz(P, c, 30)
    L.render('glass_block', (P, N @ R.T, U, Tt), thick)


def build(out):
    L = Level()
    m = {k: L.material(k, rgb=c, rough=r, metal=mt) for k, (c, r, mt) in MATS.items()}
    m['panel'] = L.material('cb_panel', rgb=(1, 1, 1), rough=1.0, emissive=(1.0, 0.86, 0.66), strength=3.0)
    m['floor_polish'] = L.material('floor_polished', image=tiles_png((205, 200, 190), (120, 116, 110)), rough=0.12)
    m['pool_tile'] = L.material('pool_tile', image=tiles_png((60, 140, 170), (40, 110, 150), n=16, grout=(220, 220, 220)),
                                rough=0.3)
    m['water'] = L.material('pool_water', extras={'lp_water': {
        'color': [0.06, 0.16, 0.18], 'normal': L.w.texture(ripple_normal(), 'image/png', 'pool_water_n'),
        'roughness': 0.03, 'opacity': 0.55}})

    T = 16   # wall thickness
    X0, X1, Y0, Y1, Z1 = -224, 224, 0, 448, 320
    # the ground: everywhere outside the pool basin, a slab 32 deep
    PX0, PX1, PY0, PY1, PZ = 700, 1100, 120, 520, -40    # the pool's basin (inside) and its floor's z
    G0, G1 = (-900, -900), (2100, 1300)   # (to 2100 east: the single-mirror room)
    ground = [((G0[0], G0[1]), (400, G1[1])),            # west, under and round the box
              ((400, G0[1]), (G1[0], PY0)), ((400, PY1), (G1[0], G1[1])),     # south and north of the pool
              ((400, PY0), (PX0, PY1)), ((PX1, PY0), (G1[0], PY1))]           # west and east of it
    for k, ((x0, y0), (x1, y1)) in enumerate(ground):
        # the box's floor is its own white slab; the polished floor east of x 300, plain ground elsewhere
        g = box_geom((x0, y0, -32), (x1, y1, 0), uv_scale=1 / 256.0)
        L.solid('ground%d' % k, g, m['floor_polish'] if x0 >= 400 else m['ground'])
    # the Cornell box: floor, ceiling, walls (the floor slab sits on the ground, 1 unit up so it does not fight it)
    L.solid('cb_floor', box_geom((X0, Y0, 0), (X1, Y1, 1)), m['cb_white'])
    L.solid('cb_ceiling', box_geom((X0 - T, Y0 - T, Z1), (X1 + T, Y1 + T, Z1 + T)), m['cb_white'])
    L.solid('cb_back', box_geom((X0 - T, Y1, 0), (X1 + T, Y1 + T, Z1)), m['cb_white'])
    L.solid('cb_left', box_geom((X0 - T, Y0 - T, 0), (X0, Y1, Z1)), m['cb_red'])
    L.solid('cb_right', box_geom((X1, Y0 - T, 0), (X1 + T, Y1, Z1)), m['cb_green'])
    D0, D1, DZ = -96, 96, 200    # the doorway
    L.solid('cb_front_l', box_geom((X0, Y0 - T, 0), (D0, Y0, Z1)), m['cb_white'])
    L.solid('cb_front_r', box_geom((D1, Y0 - T, 0), (X1, Y0, Z1)), m['cb_white'])
    L.solid('cb_front_top', box_geom((D0, Y0 - T, DZ), (D1, Y0, Z1)), m['cb_white'])
    # the outside of the box is the same boxes (their outer faces); a roof slab over it, darker
    L.solid('cb_roof', box_geom((X0 - T - 8, Y0 - T - 8, Z1 + T), (X1 + T + 8, Y1 + T + 8, Z1 + T + 12)), m['cb_outer'])
    # the ceiling panel: a thin emissive slab just under the ceiling, and the light under it
    L.solid('cb_panel', box_geom((-64, 160, Z1 - 2), (64, 288, Z1)), m['panel'], collide=False)
    L.light('cb_light', (0, 224, Z1 - 28), (1.0, 0.86, 0.66), 300.0, 22.0)

    # inside: the spheres and the tall box
    S = [('sph_mirror', (0, 230, 60), 60), ('sph_gold', (120, 350, 52), 52), ('sph_alu_rough', (0, 110, 34), 34),
         ('sph_blue_gloss', (-130, 130, 38), 38), ('sph_matte', (130, 140, 38), 38)]
    for name, c, r in S:
        L.render(name, sphere_geom(c, r), m[name])
        L.collide(name, box_geom(np.subtract(c, r * 0.8), np.add(c, r * 0.8)))
    P, N, U, Tt = box_geom((-160, 320, 1), (-60, 420, 200))
    c = np.array([-110, 370, 0.0])
    P, R = rotz(P, c, 18)
    N = N @ R.T
    L.render('cb_tallbox', (P, N, U, Tt), m['cb_white'])
    L.collide('cb_tallbox', (P, N, U, Tt))

    # outdoors: the pool (basin walls, a tiled floor, the water and its swim volume), pillars, spheres
    L.solid('pool_floor', box_geom((PX0, PY0, PZ - 16), (PX1, PY1, PZ)), m['pool_tile'])
    for k, (lo, hi) in enumerate((((PX0, PY0, PZ), (PX1, PY0 + 8, 0)), ((PX0, PY1 - 8, PZ), (PX1, PY1, 0)),
                                  ((PX0, PY0, PZ), (PX0 + 8, PY1, 0)), ((PX1 - 8, PY0, PZ), (PX1, PY1, 0)))):
        L.solid('pool_wall%d' % k, box_geom(lo, hi, uv_scale=1 / 64.0), m['pool_tile'])
    WZ = -10
    L.render('pool_water', quad_geom([(PX0, PY0, WZ), (PX1, PY0, WZ), (PX1, PY1, WZ), (PX0, PY1, WZ)], (0, 0, 1),
                                     [(0, 0), (6, 0), (6, 6), (0, 6)]), m['water'])
    L.collide('pool_volume', box_geom((PX0 + 8, PY0 + 8, PZ), (PX1 - 8, PY1 - 8, WZ)), contents=('water',))
    for k, (x, y, mat) in enumerate(((640, 60, 'stone'), (1160, 60, 'chrome'), (640, 580, 'chrome'),
                                     (1160, 580, 'stone'), (900, 760, 'stone'))):
        L.solid('pillar%d' % k, box_geom((x - 20, y - 20, 0), (x + 20, y + 20, 280), uv_scale=1 / 64.0), m[mat])
    for name, c, r, mat in (('out_chrome', (560, 320, 48), 48, 'chrome'), ('out_copper', (1240, 330, 44), 44, 'sph_copper')):
        L.render(name, sphere_geom(c, r), m[mat])
        L.collide(name, box_geom(np.subtract(c, r * 0.8), np.add(c, r * 0.8)))
    # a wall north of the pool for shadows and bounce: half red, half white
    L.solid('north_wall_a', box_geom((560, 900, 0), (900, 940, 240)), m['cb_red'])
    L.solid('north_wall_b', box_geom((900, 900, 0), (1240, 940, 240)), m['cb_white'])

    build_bays(L, m)
    build_mirror1(L, m)
    build_north_bays(L, m)

    # spawns: two at the box's doorway facing in, two outdoors facing the pool (40 up: the box is -24..40)
    L.spawn('spawn_box_a', (-40, -160, 40), 90)
    L.spawn('spawn_box_b', (40, -160, 40), 90)
    L.spawn('spawn_pool_a', (600, -200, 40), 45)
    L.spawn('spawn_pool_b', (900, -260, 40), 90)
    # the playable boundary: player clip round the ground
    for k, (lo, hi) in enumerate((((G0[0] - 32, G0[1] - 32, -64), (G1[0] + 32, G0[1], 1200)),
                                  ((G0[0] - 32, G1[1], -64), (G1[0] + 32, G1[1] + 32, 1200)),
                                  ((G0[0] - 32, G0[1], -64), (G0[0], G1[1], 1200)),
                                  ((G1[0], G0[1], -64), (G1[0] + 32, G1[1], 1200)))):
        L.collide('clip%d' % k, box_geom(lo, hi), contents=('playerclip',))

    out.mkdir(parents=True, exist_ok=True)
    glb = out / 'rt_showcase.glb'
    L.w.save(str(glb), extras={'levelport': {'units_per_metre': UPM, 'source': 'xenjk rt_showcase (generated)',
                                             'worldspawn': {'message': 'RT Showcase'}}})
    (out / 'rt_showcase.xenv').write_text(XENV, encoding='ascii')
    (out / 'cameras.json').write_text(json.dumps(CAMERAS, indent=1), encoding='utf-8')
    print('wrote', glb, 'and rt_showcase.xenv')


# the scene environment: clear noon-ish sun from the north-east (so none enters the box's doorway), dry, the analytic
# sky; the raster's own glossy reflections, AO and screen bounce on, so r_rt 0 is the scene's best raster look
XENV = """xenv 1
# rt_showcase (tools/levelport/rt_showcase.py): clear day, sun from the north-east
time day
sun 1 0.95 0.88 100 70 52
r_sceneSun 3.0
r_sceneAmbient 0.30 0.36 0.48
r_sceneSky 1
r_sceneSkyZenith 0.20 0.38 0.85
r_sceneSkyHorizon 0.62 0.72 0.85
r_sceneSkyGround 0.20 0.22 0.18
r_sceneFog 178 192 206
r_sceneFogDensity 0.0004
r_sceneExposure 1.0
r_sceneCharSun 1
r_sceneWet 0
r_sceneAO 1
r_sceneBounce 1
r_sceneSsrGlossy 0.5
"""


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', required=True)
    a = ap.parse_args()
    build(Path(a.out))


if __name__ == '__main__':
    main()
