"""rt_waterfall.py -- a small ray-tracing showcase garden (docs/renderer-raytracing.md, 11.14-11.17): a waterfall falling
from a layered cliff into an organic pond, a vermilion taiko-bashi (drum) bridge over it, stepping stones, mossy rocks,
Japanese maples and black pines, stone lanterns, koi and water lilies, at dusk. v3 (11.17) is the art pass: every
texture and mesh is generated (rt_waterfall_art.py: procedural PBR sets with normal and roughness maps; no downloaded
assets; WF_ASSETS=<dir> swaps in a scanned set per material, see load_override).

A levelport glTF with both layers (render nodes for gltf2scene.py, collision, spawns), its scene environment and the
waterfall's flow record (maps/rt_waterfall.xw3b: the sheets' images scrolled down the fall, scene.frag -8).

    python tools/levelport/rt_waterfall.py --out <dir>      # <dir>/rt_waterfall.glb, .xenv, cameras.json

then (docs/guide/levelport.md, section C), the BSP (collision beside the render scene) and the scene:

    Q3MAP2=<q3map2.exe> XENJK_GAMEDATA=<jka-base> python tools/levelport/gltf2map.py <dir>/rt_waterfall.glb \
        rt_waterfall --out <bsp build> --no-render --sky yavin --sun "1 0.62 0.36 250 240 14" --light fast --vis none
    python tools/levelport/gltf2scene.py <dir>/rt_waterfall.glb rt_waterfall --out <scene build> --env <dir>/rt_waterfall.xenv
    python tools/levelport/rt_waterfall.py --flow <scene build>     # adds maps/rt_waterfall.xw3b to the scene's pack

Layout (Quake units, 37.5 a metre, z up; the camera looks north): a pond inside x -340..340, y -260..440 (its outline
organic, pond_d), its water at z -8; a cliff north of it (its face about y 460, 360 high, curving forward at the sides)
with the waterfall (x -95..95) falling from a notch at z 330 into the pond; the bridge across the pond east-west at y 120
(span 880, rise 120: a circular arc); stepping stones from the south bank to Tifa's low flat stone at (-60, 20).
Env (debug): WF_TIFA_TOP, WF_TIFA_R, WF_WATER_N, WF_WATER_TILE, WF_RIPPLE, WF_SKIP (comma list: trees, cover, rocks, koi),
WF_TEXCACHE (a folder: generated textures kept between runs), WF_ASSETS, WF_UNDERSTORY (Poly Haven glTF root).
"""
import argparse
import json
import math
import os
import pickle
import io
import struct
import sys
import zipfile
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from rt_showcase import Level, box_geom, quad_geom, q2g, q2g_n, PT, UPM as UPM_G  # noqa: E402
import rt_waterfall_art as A  # noqa: E402
import rt_waterfall_finishes as finishes
import rt_waterfall_koi as koi
import rt_waterfall_plunge as plunge
import rt_waterfall_current as current
import rt_waterfall_collision as collision
import rt_waterfall_furin as furin
from rt_waterfall_spray import pack_spray
from rt_waterfall_lilies import build_lilies
import rt_waterfall_valley as valley  # noqa: E402
from rt_waterfall_maple import fallen  # noqa: E402
from rt_waterfall_art import sstep, sweep, member, lathe, tube, card, rock, merge, mesh  # noqa: E402

UPM = 37.5
MAP = 'rt_waterfall'
WZ = -8.0                        # the pond's water
PX0, PX1, PY0, PY1, PZ = -340, 340, -260, 440, -64     # the pond's bounds and its floor
CLIFF_Y, CLIFF_Z = 460, 360      # the cliff's face and top
FALL_X, FALL_TOP = 95, 330       # the waterfall's half width, its lip
BR_Y, BR_W, BR_S, BR_H = 120, 100, 440, 120            # the bridge: y, deck width, half span, rise
BR_R = (BR_S ** 2 + BR_H ** 2) / (2 * BR_H)            # its arc's radius
BR_ZC = BR_H - BR_R

CAMERAS = {    # setviewpos x y z yaw (a spectator: the view where it is put, about level)
    'arrival': '-124 -615 54 80',
    'approach': '-160 -489 58 77',
    'steps': '-165 -335 47 75',
    'pool': '-60 14 18 86',
    'reverse': '0 112 155 265',
    'stone': '-60 20 40 270',
    'wide': '0 -720 150 90',
    'low': '-60 -520 40 90',
    'bridge': '-520 -420 120 60',
}
TIFA_STONE = (-60, 20)         # the stepping stone Tifa stands on
TIFA_TOP = float(os.environ.get('WF_TIFA_TOP', '-5.5'))    # its top, 2.5 units over the water
TIFA_R = float(os.environ.get('WF_TIFA_R', '15'))          # its radius at the top
HERO_LANTERN = (45, 15, 0.62)      # a small lantern on a rock in the water, east of her (out of the sun's line)
SKIP = set(os.environ.get('WF_SKIP', '').split(','))
CLIFF_UV = float(os.environ.get('WF_CLIFF_UV', '384'))     # the cliff's texture: units a repeat
# WF_NIGHT 1 (11.19, the dynamic-light showcase): a moonlit night (XENV_NIGHT), the stone lanterns dimmed (LAMP), toro
# nagashi afloat on the pond (TORO: x, y, yaw); their flame lights are the renderer's r_rtTestCandles at TORO_LIGHT_Z
NIGHT = os.environ.get('WF_NIGHT', '0') == '1'
LAMP = float(os.environ.get('WF_LAMP', '2.8' if NIGHT else '1'))
TORO = ((-205, 55, 0.3), (-128, 178, 1.1), (-262, 205, 0.7), (150, 62, 0.5), (232, 182, 1.3), (-20, 236, 0.2),
        (95, -78, 0.9), (-232, -66, 0.4), (60, 300, 0.8))
TORO_LIGHT_Z = WZ + 13.0
TORO_WANDER = (24, 16, 22, 26, 22, 20, 24, 22, 18)   # how far each drifts (units; clear of the piers and stones)
# The rails stop players. Preserve the opt-out for legacy camera comparisons.
RAILCLIP = os.environ.get('WF_RAILCLIP', '1') == '1'
# WF_FALL 4 (11.20, the default): the curved, layered waterfall (build_fall4); 3: v3's strands and two flat sheets
FALL4 = os.environ.get('WF_FALL', '4') == '4'
FALL_LIGHT = float(os.environ.get('WF_FALL_LIGHT', '30'))    # (night) the fall's two uplights' power
FALLCOL = []        # (q3 positions, rgba u8): the aerated fall's vertices' colour (aeration, opacity), add_flow's stream


def in_reflection_zone(x, y):
    """the water between the hero camera and Tifa, and her reflection: kept clear of pads, leaves and koi"""
    return -260 < x < 60 and -130 < y < 115


def arc_z(x):
    x = np.asarray(x, float)
    return np.where(np.abs(x) <= BR_S, BR_ZC + np.sqrt(np.maximum(BR_R ** 2 - x ** 2, 0)), 0.0)


# ------------------------------------------------------------------ ground shapes

POND_C = (0.0, (PY0 + PY1) / 2.0)
POND_A = (335.0, (PY1 - PY0) / 2.0)


def pond_d(x, y):
    """about the distance to the pond's shore (negative in the water): a superellipse fitted to the pond's bounds,
    its rim wobbled by noise (less where the bridge's abutments stand)"""
    x, y = np.asarray(x, float), np.asarray(y, float)
    dx, dy = (x - POND_C[0]) / POND_A[0], (y - POND_C[1]) / POND_A[1]
    p = 2.8
    rho = (np.abs(dx) ** p + np.abs(dy) ** p) ** (1 / p)
    th = np.arctan2(dy, dx)
    q = np.stack([np.cos(th) * 2.2 + 5, np.sin(th) * 2.2 + 5], -1)
    wob = 0.09 * (A.fbm_pts(q, 77, 3) - 0.5) * 2
    wob = wob * (1 - 0.85 * sstep(110, 60, np.abs(y - BR_Y)))
    return (rho / (1 + wob) - 1) * min(POND_A)


def ground_z(x, y):
    """the banks' and the pond basin's height"""
    x, y = np.asarray(x, float), np.asarray(y, float)
    d = pond_d(x, y)
    und = 6 * (A.fbm_pts(np.stack([x / 260, y / 260], -1), 11, 4) - 0.5) * sstep(20, 140, d)
    hills = 190 * sstep(650, 1300, np.abs(x)) + 170 * sstep(-750, -1350, y)
    hills = hills * (0.7 + 0.6 * A.fbm_pts(np.stack([x / 400, y / 400], -1), 12, 3))
    bank = -9 + 9 * sstep(0, 40, d) + und + hills
    basin = -9 - 46 * sstep(0, 80, -d) - 14 * np.exp(-((x / 120) ** 2 + ((y - 410) / 60) ** 2))
    return np.where(d > 0, bank, basin)


def notch(x):
    return sstep(FALL_X + 50, FALL_X + 8, np.abs(np.asarray(x, float)))


def face_top(x):
    base = CLIFF_Z - 30 * notch(x)
    if not NIGHT:
        return base
    x = np.asarray(x, float)
    ridge = 68*np.sin(x/132) + 45*np.sin(x/64) + 128*(A.fbm_pts(np.stack([x/108, x*0], -1), 821, 4)-.5)
    return base + (1-notch(x))*ridge*(1-.72*sstep(420, 120, x)*sstep(0, 130, x))


def face_y(x, z):
    """the cliff face's y at (x, z): strata ledges, ridges, a talus bulge at its foot, wings curving forward, a smooth
    water-worn recess behind the fall"""
    x, z = np.asarray(x, float), np.asarray(z, float)
    wing = -300 * sstep(650, 1500, np.abs(x))
    pts = np.stack([x / 260, z / 160], -1)
    n = 50 * (A.fbm_pts(pts, 21, 4) - 0.5) + 30 * (A.fbm_pts(np.stack([x / 80, z / 70], -1), 22, 3, ridged=True) - 0.4)
    n = n + 60 * (A.fbm_pts(np.stack([x / 420, z / 2000], -1), 24, 2) - 0.5)          # buttresses and bays
    layer = (z / 55 + 0.8 * A.fbm_pts(np.stack([x / 400, z / 300], -1), 23, 2)) % 1.0
    ledge = -20 * sstep(0.72, 0.92, layer)
    talus = -34 * sstep(90, -40, z)
    nt = notch(x)
    return CLIFF_Y + wing + (n + ledge) * (1 - 0.7 * nt) + talus * (1 - 0.6 * nt) + 26 * nt


def top_z(x, y):
    """the cliff top's height (a stream channel down the middle, hills behind)"""
    x, y = np.asarray(x, float), np.asarray(y, float)
    s = y - face_y(x, face_top(x))
    hills = 170 * sstep(450, 1000, s)
    n = 8 * (A.fbm_pts(np.stack([x / 200, y / 200], -1), 31, 3) - 0.5)
    chan = -12 * sstep(FALL_X + 20, FALL_X - 20, np.abs(x)) * sstep(520, 440, s)
    return face_top(x) + 4 + n * (1 - notch(x)) + hills + chan


# ------------------------------------------------------------------ materials

class Mats:
    def __init__(self, L, cache):
        self.L, self.cache = L, cache

    def tex(self, key, fn):
        if self.cache:
            f = Path(self.cache) / (key + '.pkl')
            if f.exists():
                return pickle.loads(f.read_bytes())
            t = fn()
            f.parent.mkdir(parents=True, exist_ok=True)
            f.write_bytes(pickle.dumps(t))
            return t
        return fn()

    def pbr(self, name, key, fn, alpha=None, double_sided=False, extras=None, gloss=None):
        """a material from a TexSet (or an RGBA card array): albedo, its normal map, its roughness/metal map; gloss:
        its roughness scaled by that (a water film: the fall's wet rock, v4)"""
        ts = self.tex(key, fn)
        if not isinstance(ts, A.TexSet):
            ts = A.TexSet(ts, None, 0, None)
        ts = load_override(name, ts)
        if gloss is not None and ts.rough is not None:
            ts = A.TexSet(ts.albedo, ts.height, ts.strength, np.clip(np.asarray(ts.rough, float) * gloss, 0.05, 1.0), ts.metal)
        L = self.L
        i = L.material(name, image=A.png(ts.albedo), rough=1.0, alpha=alpha, double_sided=double_sided, extras=extras)
        m = L.w.doc['materials'][i]
        if ts.height is not None:
            nb = ts.height if isinstance(ts.height, bytes) else A.normal_png(ts.height, ts.strength)
            m['normalTexture'] = {'index': L.w.texture(nb, 'image/png', name + '_n')}
        if ts.rough is not None:
            p = m['pbrMetallicRoughness']
            p['metallicRoughnessTexture'] = {'index': L.w.texture(A.orm_png(ts.rough, ts.metal), 'image/png', name + '_orm')}
            p['roughnessFactor'] = 1.0
            p['metallicFactor'] = 1.0
        return i

    def emissive(self, name, key, fn, colour, strength):
        """an emissive material whose texture is its glow (gltf2scene: the emissive kind takes the emissive texture)"""
        img = self.tex(key, fn)
        L = self.L
        i = L.material(name, rgb=(1, 1, 1), rough=1.0, emissive=colour, strength=strength)
        L.w.doc['materials'][i]['emissiveTexture'] = {'index': L.w.texture(A.png(img), 'image/png', name + '_e')}
        return i


def load_override(name, ts):
    """WF_ASSETS=<dir>: <dir>/<material>/albedo.png (+ normal.png, OpenGL; rough.png) replaces the generated set"""
    root = os.environ.get('WF_ASSETS')
    if not root or not (Path(root) / name / 'albedo.png').exists():
        return ts
    from PIL import Image
    d = Path(root) / name
    alb = np.asarray(Image.open(d / 'albedo.png').convert('RGB'), float)
    nb = (d / 'normal.png').read_bytes() if (d / 'normal.png').exists() else None
    rough = np.asarray(Image.open(d / 'rough.png').convert('L'), float) / 255 if (d / 'rough.png').exists() else ts.rough
    return A.TexSet(alb, nb if nb is not None else ts.height, ts.strength, rough, ts.metal)


# ------------------------------------------------------------------ the garden

# Skin, centre, depth, ellipse radii (signed Y sets handedness), period,
# phase, scale. The two pairs share a route with a trailing smaller fish.
SCHOOL = [
    (0, -41, -158, 10, 46,  39, 18, 0.7, 1.25),
    (2, -41, -158, 13, 46,  39, 18, 5.4, 0.91),
    (1,  91, -160, 11, 54, -36, 20, 2.3, 1.18),
    (0,  91, -160, 14, 54, -36, 20, 1.0, 0.88),
    (2, 203, -105, 10, 36,  58, 22, 0.4, 1.11),
    (1, 148,   -1, 11, 42, -24, 17, 1.7, 1.06),
    (0,-202,  -20, 12, 24,  39, 17, 3.9, 1.17),
    (2,-221,  109, 12, 29, -41, 18, 0.2, 0.96),
    (1,   0,  138, 10, 72,  43, 26, 4.4, 1.22),
    (0, 222,  124, 10, 34, -45, 21, 1.1, 1.09),
    (2,-100,  222, 11, 48, -23, 19, 3.5, 1.23),
    (1, 102,  234, 12, 48,  24, 19, 2.0, 0.98),
]


def pond_instance(L, name, origin, primitives):
    """Pivot a floating object about its waterline in both renderers."""
    mesh = L.w.mesh(name, [
        dict(position=q2g(p-np.asarray(origin)).astype(np.float32),
             normal=q2g_n(n).astype(np.float32), uv=np.asarray(uv,np.float32),
             indices=np.asarray(tri,np.uint32), material=mat)
        for mat, (p,n,uv,tri) in primitives])
    matrix = np.eye(4)
    matrix[:3,3] = PT @ np.asarray(origin) / UPM_G
    L.w.node(name, mesh=mesh, matrix=matrix)


def build_swimmers(L, M, pond):
    # One instanced mesh per joint per skin. The renderer transforms the same
    # instances for raster and RT, including the offset to the joint pivot.
    parts, lines = {}, []
    for skin, model in enumerate(koi.create_koi(M)):
        for name, prims in model.items():
            parts[skin, name] = L.w.mesh('koi_%d_%s' % (skin, name), [
                dict(position=q2g(p - np.array(koi.JOINTS[name])).astype(np.float32),
                     normal=q2g_n(n).astype(np.float32), uv=np.asarray(uv, np.float32),
                     indices=np.asarray(tri, np.uint32), material=mat)
                for mat, (p, n, uv, tri) in prims])
    for k, (skin, x, y, depth, rx, ry, period, phase, scale) in enumerate(SCHOOL):
        if pond:
            pond.swimmer(SCHOOL[k])
        for part, name in enumerate(('body', 'tail', 'left', 'right'), 1):
            joint = np.asarray(koi.JOINTS[name]) * scale
            origin = np.array([x, y, WZ-depth]) + joint
            matrix = np.eye(4)
            matrix[:3, :3] *= scale
            matrix[:3, 3] = PT @ origin / UPM_G
            L.w.node('koi_%02d_%s' % (k, name), mesh=parts[skin, name], matrix=matrix)
            values = (*origin, rx, ry, period, phase, part, *joint)
            if pond:
                pond.lines.append(current.ride(origin, part, phase, joint))
            else:
                lines.append('swim ' + ' '.join('%.7g' % v for v in values))
    return lines


def build(out):
    L = Level()
    M = Mats(L, os.environ.get('WF_TEXCACHE'))
    pbr = M.pbr
    lac = pbr('wf_lacquer', 'urushi2', finishes.lacquer)
    deck = pbr('wf_deck', 'cedar2', finishes.planks)
    iron = pbr('wf_iron', 'iron256', lambda: A.black_iron(256))
    brass = pbr('wf_brass', 'bronze2', finishes.brass)
    granite = pbr('wf_granite', 'granite512', lambda: A.granite(512, 41, band=True, weather=0.35))
    lstone = pbr('wf_lanternstone', 'mikage2', finishes.lantern_stone)
    rockA = pbr('wf_rock', 'rockA1024', lambda: A.rock_zones(1024, 51))
    rockB = pbr('wf_rock_warm', 'rockB1024', lambda: A.rock_zones(1024, 57, tint=(116, 104, 90), lichen=0.35))
    step = pbr('wf_rock_step', 'step1024', lambda: A.step_zones(1024))
    steptop = pbr('wf_step_top', 'steptop512', lambda: A.granite(512, 47, band=False, weather=0.3, tint=(150, 146, 136), fleck=0.25))
    moss = pbr('wf_moss', 'moss512', lambda: A.moss(512, 71))
    ground = pbr('wf_ground', 'ground512', lambda: A.moss(512, 72, cols=((44, 62, 22), (66, 86, 30), (90, 104, 40), (78, 74, 40)),
                                                             soil=0.45, leaves=0.05))
    shore = pbr('wf_shore', 'shore512', lambda: A.pebbles(512, 81, wet=0.8))
    bed = pbr('wf_pondbed', 'bed512', lambda: A.pebbles(512, 82, wet=1.0, silt=1.0))
    cliff = pbr('wf_cliff', 'cliff1024', lambda: A.cliff(1024))
    cliff_wet = pbr('wf_cliff_wet', 'cliffw1024', lambda: A.cliff(1024, 95, wet=1.0), gloss=0.45 if FALL4 else None)
    bark_m = pbr('wf_bark', 'barkm512', lambda: A.bark(512, 101))
    bark_p = pbr('wf_bark_pine', 'barkp512', lambda: A.bark(512, 102, 'pine'))
    CUT = dict(alpha='MASK', double_sided=True)
    maple = pbr('wf_maple', 'maple512', lambda: A.maple_card(512, 111), **CUT)
    maple2 = pbr('wf_maple_gold', 'maple2_512', lambda: A.maple_card(512, 112, palette=((222, 120, 30), (236, 160, 44), (204, 82, 24),
                                                                                         (190, 150, 40), (240, 186, 60))), **CUT)
    pine = pbr('wf_pine', 'pine512', lambda: A.pine_card(512), **CUT)
    fern = pbr('wf_fern', 'fern512', lambda: A.fern_card(512), **CUT)
    tuft = pbr('wf_tuft', 'grass256', lambda: A.grass_card(256), **CUT)
    iris = pbr('wf_iris', 'iris256', lambda: A.grass_card(256, 222, flowers=True), **CUT)
    leaf = pbr('wf_leaf', 'fallen256', fallen, **CUT)
    paper = M.emissive('wf_lantern_glow', 'paper256', lambda: A.paper(256), (1.0, 0.72, 0.42), 1.5)
    lip_y = float(face_y(0.0, FALL_TOP))
    pool, ledges = plunge.footprints(fall_foot(lip_y), WZ, SHELVES if NIGHT else ())
    impact = {}
    pond = None
    if FALL4:
        bounds = (PX0-30, PX1+30, PY0-30, PY1+30)
        field = plunge.flow_field(bounds, pool)
        if NIGHT:
            pond = current.Pond(field, bounds, WZ)
        impact = {'impact': {
            'field': L.w.texture(A.png(field), 'image/png', 'wf_current'),
            'bubbles': L.w.texture(A.png(plunge.bubbles()), 'image/png', 'wf_bubbles')}}
    water = L.material('wf_water', extras={'lp_water': {
        **impact,
        'color': [0.022, 0.13, 0.145], 'roughness': 0.03, 'opacity': 0.61,
        'normal': L.w.texture(ripple_normal(s=float(os.environ.get('WF_RIPPLE', '0.012'))), 'image/png', 'wf_water_n'),
        # a calm pond (gltf2scene's xwat: the default 0.8 strength over 4 m tiles is open water's swell)
        'xwat': {'normal': float(os.environ.get('WF_WATER_N', '0.06')), 'tile': float(os.environ.get('WF_WATER_TILE', '1.5')),
                 'speed': 0.03, 'visibility': 1.32}}})
    # (the stream on the cliff top: a dark glossy surface, not a second water plane beside the pond's)
    stream = L.material('wf_stream', rgb=(0.02, 0.05, 0.05), rough=0.06)
    BL = dict(alpha='BLEND', double_sided=True)
    if not FALL4:
        fall_core = pbr('wf_fall_core', 'fallo', lambda: A.fall_opaque())
        fall1 = pbr('wf_fall', 'fall1', lambda: A.fall_sheet(256, 1024, 191), **BL)
        fall2 = pbr('wf_fall2', 'fall2', lambda: A.fall_sheet(256, 1024, 197, density=0.8), **BL)
        foam = pbr('wf_foam', 'foam512', lambda: A.foam(512), **BL)
        mistm = pbr('wf_mist', 'mist256', lambda: A.mist(256), **BL)

    groups = {}         # material -> [geoms]: merged into one node each at the end

    def add(mat, g, key=None):
        if g is not None and len(g[0]):
            groups.setdefault((key or '', mat), []).append(g)

    # ---------------------------------------------------------- terrain: banks, the shore's pebbles, the pond's bed
    step_ = 16
    xs = np.arange(-1500, 1500 + 1, step_, dtype=float)
    ys = np.arange(-1500, CLIFF_Y + 80 + 1, step_, dtype=float)
    X, Y = np.meshgrid(xs, ys)
    Z = ground_z(X, Y)
    P, UV, T = A.grid_mesh(X, Y, Z, X / 128.0, -Y / 128.0)
    N = A.smooth_normals(P, T)
    zc = P[T][:, :, 2].mean(1)
    lab = np.where(zc > -5.5, 0, np.where(zc > -16, 1, 2))
    for k, mat in ((0, ground), (1, shore), (2, bed)):
        add(mat, A.split_by(P, UV, T, N, lab, k), 'terrain')
    L.render('pond_water', quad_geom([(PX0 - 30, PY0 - 30, WZ), (PX1 + 30, PY0 - 30, WZ), (PX1 + 30, PY1 + 30, WZ),
                                      (PX0 - 30, PY1 + 30, WZ)], (0, 0, 1), [(0, 0), (1, 0), (1, 1), (0, 1)]), water)
    # The visible shoreline cuts into the water. A rectangular floor at
    # the rim left dry land swimmable and a sheer step along each bank.
    G0, G1 = (-1100, -1200), (1100, CLIFF_Y + 40)
    collision.terrain(L, P, np.array(G0)-step_, (G1[0]+step_, CLIFF_Y-60+step_), PZ-32)
    L.collide('pond_volume', box_geom((PX0-30, PY0-30, PZ-12), (PX1+30, PY1+30, WZ)), contents=('water',))

    # ---------------------------------------------------------- the cliff: a layered face, a lip, the top with its stream
    cx = np.arange(-1500, 1500 + 1, 16, dtype=float)
    # (11.22) 8-unit columns where the wet rock beside the fall meets the dry: the seam is stepped by whole quads there
    cx = np.unique(np.r_[cx, np.arange(-216, 217, 8, dtype=float)])
    ftop = face_top(cx)
    rows = 46
    s = np.linspace(0, 1, rows)
    Zf = -70 + s[:, None] * (ftop[None, :] + 70)
    Xf = np.repeat(cx[None, :], rows, 0)
    Yf = face_y(Xf, Zf)
    ylip = Yf[-1]
    Xf = np.r_[Xf, cx[None, :], cx[None, :]]
    Yf = np.r_[Yf, (ylip + 6)[None, :], (ylip + 16)[None, :]]
    Zf = np.r_[Zf, (ftop + 3)[None, :], (ftop + 4)[None, :]]
    # u: along the face's curve (the wings turn toward the camera), v: down
    arc = np.r_[0, np.cumsum(np.hypot(np.diff(cx), np.diff(ylip)))]
    Uf = np.repeat((arc - arc[len(arc) // 2])[None, :], Xf.shape[0], 0) / CLIFF_UV
    P, UV, T = A.grid_mesh(Xf, Yf, Zf, Uf, -Zf / CLIFF_UV)
    # the wet face (cliff_wet) beside the fall: picked per quad (11.22; per triangle by its centre, the two halves of the
    # quads astride |x| = 150 fell on either side: a sawtooth of dark triangles down both edges, raster and RT alike),
    # its edge wandering with height (a stain, not a ruled line)
    q0 = T[:len(T) // 2, 0]
    qc = (P[q0] + P[q0 + 1] + P[q0 + Xf.shape[1]] + P[q0 + Xf.shape[1] + 1]) / 4
    edge = FALL_X + 50 + 22 * (A.fbm_pts(np.c_[qc[:, 2] / 70.0, np.sign(qc[:, 0]) * 3.0], 93, 3) - 0.5) * 2
    qlab = np.where((np.abs(qc[:, 0]) < edge) & (qc[:, 2] < FALL_TOP + 2), 1, 0)
    lab = np.r_[qlab, qlab]
    N = A.smooth_normals(P, T)
    if N[:, 1].mean() > 0:      # (outward is toward the pond, -y)
        T = T[:, ::-1]
        N = -N
    add(cliff, A.split_by(P, UV, T, N, lab, 0), 'cliff')
    add(cliff_wet, A.split_by(P, UV, T, N, lab, 1), 'cliff')
    ss = np.arange(0, 1001, 20, dtype=float)
    Xt = np.repeat(cx[None, :], len(ss), 0)
    Yt = (ylip + 14)[None, :] + ss[:, None]
    Zt = top_z(Xt, Yt)
    P, UV, T = A.grid_mesh(Xt, Yt, Zt, Xt / 128.0, -Yt / 128.0)
    N = A.smooth_normals(P, T)
    if N[:, 2].mean() < 0:
        T = T[:, ::-1]
        N = -N
    add(ground, A.split_by(P, UV, T, N, np.zeros(len(T), int), 0), 'cliff_top')
    L.render('stream', quad_geom([(-FALL_X - 30, lip_y + 2, FALL_TOP + 1), (FALL_X + 30, lip_y + 2, FALL_TOP + 1),
                                  (FALL_X + 30, lip_y + 520, FALL_TOP + 1), (-FALL_X - 30, lip_y + 520, FALL_TOP + 1)],
                                 (0, 0, 1), [(0, 0), (2, 0), (2, 6), (0, 6)]), stream)
    L.collide('cliff_face', box_geom((-1100, CLIFF_Y - 60, -48), (1100, CLIFF_Y + 40, CLIFF_Z)))

    # ---------------------------------------------------------- the waterfall
    if FALL4:
        fall_bottom_y = build_fall4(L, M, pbr, add, lip_y, pool + ledges)
    else:
        # ---------------------------------------------------------- the waterfall: strands over the lip, scrolled sheets, foam, mist
        def fall_path(n=26):
            pts = [(lip_y + 40, FALL_TOP + 1.5), (lip_y + 14, FALL_TOP + 1.5), (lip_y + 2, FALL_TOP + 0.5), (lip_y - 7, FALL_TOP - 5)]
            for k in range(1, n + 1):
                t = k / n
                pts.append((lip_y - 7 - 30 * t - 22 * t * t, FALL_TOP - 5 + (WZ - 2 - (FALL_TOP - 5)) * t))
            return np.array(pts)
        fp = fall_path()
        fl = np.r_[0, np.cumsum(np.linalg.norm(np.diff(fp, axis=0), axis=1))]
        fall_bottom_y = float(fp[-1, 0])

        def ribbon(x0, x1, off, vscale, wob_seed=0):
            """a strand between x0 and x1 down the fall path, pushed off (toward the camera) by off, widening as it falls"""
            P, N, U, T = [], [], [], []
            cols = 4
            rng = np.random.default_rng(wob_seed)
            ph = rng.uniform(0, 6.28)
            for j, ((y, z), ln) in enumerate(zip(fp, fl)):
                t = max(0.0, (j - 3) / (len(fp) - 4))
                mid, half = (x0 + x1) / 2, (x1 - x0) / 2 * (1 + 0.22 * t)
                mid += 3 * math.sin(t * 5 + ph) * t
                tg = fp[min(j + 1, len(fp) - 1)] - fp[max(j - 1, 0)]
                nrm = np.array([0.0, -tg[1], tg[0]])
                nrm /= np.linalg.norm(nrm)
                if nrm[1] > 0:
                    nrm = -nrm
                for i in range(cols):
                    f = i / (cols - 1)
                    bul = math.sin(f * math.pi) * 2.5
                    P.append(np.array([mid - half + 2 * half * f, y, z]) + nrm * (off + bul))
                    N.append(nrm)
                    U.append(((mid - half + 2 * half * f) / 128.0, ln / vscale))
            for j in range(len(fp) - 1):
                for i in range(cols - 1):
                    a = j * cols + i
                    T += [(a, a + 1, a + cols), (a + 1, a + cols + 1, a + cols)]
            return mesh(P, N, U, T)
        rng = np.random.default_rng(5)
        x = -FALL_X * 1.02
        strands = []
        while x < FALL_X * 1.02:
            w = rng.uniform(16, 42)
            strands.append((x, min(x + w, FALL_X * 1.02)))
            x += w + rng.uniform(1.5, 6)
        for k, (x0, x1) in enumerate(strands):
            add(fall_core, ribbon(x0, x1, 0.0, 220.0, k), 'fall_core')
        L.render('fall_sheet', ribbon(-FALL_X * 1.04, FALL_X * 1.04, 2.5, 260.0, 99), fall1)
        L.render('fall_sheet2', ribbon(-FALL_X * 0.98, FALL_X * 0.98, 4.5, 180.0, 98), fall2)
        # the plunge: foam rings on the water, mist cards rising off it
        P, N, U, T = [], [], [], []
        for ring, (r0, r1, zo) in enumerate(((0, 120, 0.5), (50, 200, 0.8), (110, 280, 1.1))):
            base = len(P)
            for i in range(33):
                a = math.pi * i / 32
                for s_, r in ((0, r0), (1, r1)):
                    P.append((math.cos(a) * r * 1.25, fall_bottom_y + 10 - math.sin(a) * r * 0.9, WZ + zo))
                    N.append((0, 0, 1))
                    U.append((i / 32 * 3 + ring * 0.3, s_))
            for i in range(32):
                a = base + 2 * i
                T += [(a, a + 2, a + 1), (a + 1, a + 2, a + 3)]
        L.render('fall_foam', mesh(P, N, U, T), foam)
        mist = []
        rng = np.random.default_rng(17)
        for k in range(9):
            mx = rng.uniform(-FALL_X * 1.2, FALL_X * 1.2)
            my = fall_bottom_y + rng.uniform(-60, 0)
            w, h = rng.uniform(50, 90), rng.uniform(40, 90)
            yaw = rng.uniform(-0.4, 0.4)
            a = np.array([math.cos(yaw), math.sin(yaw), 0]) * w
            mist.append(card((mx, my, WZ + h * 0.8), a, (0, 0, -h)))
        L.render('fall_mist', merge(*mist), mistm)

    # ---------------------------------------------------------- the bridge (taiko-bashi)
    y0, y1 = BR_Y - BR_W / 2, BR_Y + BR_W / 2
    th0 = math.asin(BR_S / BR_R)
    arclen = 2 * th0 * BR_R

    def arc_pts(n, inset=0.0, y=0.0, dz=0.0):
        """points along the deck's arc (z the deck's top) at y, raised dz; inset: arc length kept off each end"""
        t0 = -th0 + inset / BR_R
        th = np.linspace(t0, -t0, n)
        return np.c_[BR_R * np.sin(th), np.full(n, y), BR_ZC + BR_R * np.cos(th) + dz]

    def at_len(sl):
        """(x, z, theta) at arc length sl from the west end"""
        th = -th0 + sl / BR_R
        return BR_R * math.sin(th), BR_ZC + BR_R * math.cos(th), th
    # deck planks: boards across the width, small gaps, each a little different
    rng = np.random.default_rng(41)
    pw, gap = 10.5, 1.3
    nplank = int(arclen / (pw + gap))
    planks = []
    for k in range(nplank):
        x, z, th = at_len((k + 0.5) * arclen / nplank)
        tng = np.array([math.cos(th), 0, -math.sin(th)])
        up = np.array([math.sin(th), 0, math.cos(th)])
        c = np.array([x, 0, z]) - up * (1.5 + rng.uniform(0, 0.25))
        planks.append(finishes.deck_uv(sweep(np.array([c + (0, y0 - 1, 0), c + (0, y1 + 1, 0)]), -tng, pw - rng.uniform(0, 0.8), 3.0,
                            chamfer=0.6, uscale=118.0, u0=rng.uniform(0, 1)), k))
    add(deck, merge(*planks), 'br_deck')
    parts_l, parts_i, parts_g, parts_b = [], [], [], []
    path = arc_pts(72)
    for yy, sg in ((y0 - 4, -1), (y1 + 4, 1)):
        # the fascia girder (a curb 2 over the deck, the planks' ends hidden in it) and the inner beam under the deck
        parts_l.append(sweep(path + (0, yy, 0), (0, 1, 0), 8, 24, centre=(0, -10), uscale=96.0, u0=0.3 * sg))
        parts_l.append(sweep(path + (0, yy - sg * 26, 0), (0, 1, 0), 8, 12, centre=(0, -9), uscale=96.0))
    # cross beams under the deck, their ends through the fascia with iron caps
    ncb = 11
    for k in range(ncb):
        x, z, th = at_len((k + 0.5) * arclen / ncb)
        tng = np.array([math.cos(th), 0, -math.sin(th)])
        up = np.array([math.sin(th), 0, math.cos(th)])
        c = np.array([x, 0, z]) - up * 20
        parts_l.append(sweep(np.array([c + (0, y0 - 12, 0), c + (0, y1 + 12, 0)]), -tng, 8, 10, uscale=96.0, u0=k * 0.21))
        for ye, sg in ((y0 - 12, -1), (y1 + 12, 1)):
            parts_i.append(sweep(np.array([c + (0, ye, 0), c + (0, ye + sg * 1.6, 0)]), -tng, 9.4, 11.4, uscale=32.0))
    # piers: two posts each on granite footings in the pond, iron bands at the water line, a tie beam and a cap beam
    for px in (-290, -150, 150, 290):
        ztop = float(arc_z(px)) - 25
        zb = float(ground_z(px, BR_Y)) + 12
        for py in (y0 + 4, y1 - 4):
            L.collide('pier_%d_%d' % (px,py), box_geom((px-5.5, py-5.5, zb-14), (px+5.5, py+5.5, ztop)))
            L.collide('footing_%d_%d' % (px,py), box_geom((px-11, py-11, zb-14), (px+11, py+11, zb)))
            parts_g.append(member((px, py, zb - 14), (px, py, zb), (1, 0, 0), 22, 22, chamfer=2.5, uscale=64.0))
            parts_l.append(member((px, py, zb), (px, py, ztop - 9), (1, 0, 0), 11, 11, chamfer=3.2, uscale=96.0, u0=py * 0.01))
            for z0_, z1_ in ((WZ - 2, WZ + 5), (ztop - 15, ztop - 9)):
                parts_i.append(member((px, py, z0_), (px, py, z1_), (1, 0, 0), 12.2, 12.2, chamfer=3.4, uscale=32.0))
        parts_l.append(member((px, y0 - 10, ztop - 4.5), (px, y1 + 10, ztop - 4.5), (-1, 0, 0), 10, 9, uscale=96.0))
        zt = WZ + (ztop - WZ) * 0.42
        parts_l.append(member((px, y0 - 6, zt), (px, y1 + 6, zt), (-1, 0, 0), 5, 8, uscale=96.0))
        for ye, sg in ((y0 - 10, -1), (y1 + 10, 1)):
            parts_i.append(member((px, ye, ztop - 4.5), (px, ye + sg * 1.5, ztop - 4.5), (-1, 0, 0), 11, 10, uscale=32.0))
    # railings: posts, three rails, struts, iron sleeves; giboshi on the end posts and at the crest
    npost = 12
    post_len = [k * arclen / npost for k in range(npost + 1)]
    for yy in (y0 - 4, y1 + 4):
        for k, sl in enumerate(post_len):
            end = k in (0, npost)
            sl = min(max(sl, 7), arclen - 7)
            x, z, th = at_len(sl)
            if end:
                parts_l.append(member((x, yy, z - 8), (x, yy, z + 60), (1, 0, 0), 12, 12, chamfer=2.0, uscale=96.0))
                parts_i.append(member((x, yy, z + 58), (x, yy, z + 61), (1, 0, 0), 13, 13, chamfer=2.0, uscale=32.0))
                parts_b.append(giboshi((x, yy, z + 61), 1.0))
            else:
                parts_l.append(member((x, yy, z + 2), (x, yy, z + 49), (1, 0, 0), 7, 7, chamfer=1.2, uscale=96.0, u0=k * 0.3))
                parts_i.append(member((x, yy, z + 48.5), (x, yy, z + 50.5), (1, 0, 0), 8, 8, chamfer=1.2, uscale=32.0))
                if k == npost // 2:
                    parts_b.append(giboshi((x, yy, z + 50.5), 0.75))
                # the top rail's iron sleeve at the post
                seg = np.array([[at_len(sl - 4.5)[0], yy, at_len(sl - 4.5)[1] + 44], [x, yy, z + 44],
                                [at_len(sl + 4.5)[0], yy, at_len(sl + 4.5)[1] + 44]])
                parts_i.append(sweep(seg, (0, 1, 0), 7.2, 7.2, chamfer=2.0, uscale=32.0))
            if k < npost:
                xm, zm, _ = at_len((post_len[k] + post_len[k + 1]) / 2)
                parts_l.append(member((xm, yy, zm + 29), (xm, yy, zm + 41), (1, 0, 0), 3.2, 3.2, chamfer=0.6, uscale=96.0))
        rp = arc_pts(72, inset=7, y=yy)
        parts_l.append(sweep(rp + (0, 0, 44), (0, 1, 0), 6, 6, chamfer=1.8, uscale=96.0, u0=0.11))
        parts_l.append(sweep(rp + (0, 0, 26), (0, 1, 0), 3.6, 7, chamfer=0.8, uscale=96.0, u0=0.52))
        parts_l.append(sweep(rp + (0, 0, 5.5), (0, 1, 0), 6, 5, chamfer=1.0, uscale=96.0, u0=0.77))
    add(lac, merge(*parts_l), 'br_lacquer')
    add(iron, merge(*parts_i), 'br_iron')
    add(brass, merge(*parts_b), 'br_brass')
    if NIGHT:
        valley.bridge_lamps(add, M, arc_z, y0, y1)
        for side, yy in ((-1, y0-8.2), (1, y1+8.2)):
            add(brass, sweep(path + (0, yy, -3), (0, 1, 0), 1, 1.5), 'br_brass')
    # stone abutments: courses of cut granite facing the pond, coping slabs, a landing at each foot
    rng = np.random.default_rng(43)
    blocks = parts_g
    for sg in (-1, 1):
        L.collide('abutment_%d' % sg, box_geom((sg*330-9, y0-44, -52), (sg*330+9, y1+44, 4.5)))
        for row, zb in enumerate(np.arange(-52, 0, 13)):
            yy = y0 - 44 + rng.uniform(0, 12)
            face = 326 + (row * 1.8)       # battered: each course a little further back
            while yy < y1 + 44:
                ln = rng.uniform(16, 32)
                ye = min(yy + ln, y1 + 44)
                inset = rng.uniform(-1.2, 1.2)
                x_in, x_out = sg * (face + inset), sg * (face + 34)
                blocks.append(member((min(x_in, x_out), (yy + ye) / 2, zb + 6.3), (max(x_in, x_out), (yy + ye) / 2, zb + 6.3),
                                     (0, 1, 0), ye - yy - 0.8, 12.4, chamfer=1.8, uscale=64.0, u0=rng.uniform(0, 1)))
                yy = ye
        for k in range(4):
            ya = y0 - 44 + k * (BR_W + 88) / 4
            blocks.append(member((sg * 322, ya + 23.5, 2), (sg * 372, ya + 23.5, 2), (0, 1, 0), 46.6, 5, chamfer=1.5, uscale=64.0))
        for k in range(3):
            xa = sg * (BR_S - 6 + k * 16)
            blocks.append(member((xa, y0 - 12, 0.5), (xa, y1 + 12, 0.5), (1, 0, 0), 15.4, 4, chamfer=1.2, uscale=128.0))
    add(granite, merge(*blocks), 'br_stone')
    # the bridge's collision: the deck's arc and its rails
    # (one convex piece per segment: gltf2map hulls a concave mesh, and the hull of the whole arc is a dome over the pond)
    cp = arc_pts(25)
    for k in range(len(cp) - 1):
        seg = cp[k:k + 2]
        L.collide('bridge_deck%d' % k, sweep(seg + (0, BR_Y, 0), (0, 1, 0), BR_W + 16, 8, centre=(0, -4)))
        for yy in (y0 - 4, y1 + 4) if RAILCLIP else ():
            # Vertical ends meet exactly along the arch. The open rails
            # block movement without forming a solid wall for projectiles.
            (xa, _, za), (xb, _, zb) = seg
            rail = box_geom((xa, yy-3.5, -2), (xb, yy+3.5, 47))
            rail[0][:, 2] += np.interp(rail[0][:, 0], [xa, xb], [za, zb])
            L.collide('bridge_rail%d_%d' % (k, yy), rail, contents=('playerclip', 'detail'))

    # ---------------------------------------------------------- stepping stones (to Tifa's stone) and garden paths
    for k, (x, y) in enumerate(((-150, -235), (-135, -165), (-145, -95), (-125, -30), TIFA_STONE)):
        if (x, y) == TIFA_STONE:    # her low flat slab: its sides steep, nothing of it between the eye and her reflection
            body, cap = rock((x, y, TIFA_TOP - 3), (TIFA_R, TIFA_R * 0.85, 9), 300 + k, WZ, sub=4, cuts=2, rough=0.07,
                             flat=TIFA_TOP, moss=0)
            r, top = TIFA_R, TIFA_TOP
        else:
            r, top = 26, 4.0
            body, cap = rock((x, y, top - 18), (r, r * 0.85, 22), 300 + k, WZ, sub=4, cuts=3, rough=0.1, flat=top, moss=0)
        add(step, body, 'steps')
        add(steptop, cap, 'steps')
        L.collide('stone%d_top' % k, box_geom((x - r * 0.7, y - r * 0.6, -20), (x + r * 0.7, y + r * 0.6, top)))
    rng = np.random.default_rng(45)
    paths = [[(-165, -300), (-190, -350), (-217, -395), (-222, -440), (-210, -490), (-193, -535),
              (-160, -576), (-124, -615), (-109, -661), (-114, -709)],
             [(-470, 100), (-510, 128), (-550, 104), (-592, 130), (-635, 110)],
             [(470, 140), (512, 112), (552, 136), (596, 112)]]
    for pi_, pts in enumerate(paths):
        for k, (x, y) in enumerate(pts):
            r = rng.uniform(21, 28) if pi_ == 0 else rng.uniform(15, 21)
            gz = float(ground_z(x, y))
            body, cap = rock((x, y, gz - 3), (r, r * rng.uniform(0.75, 0.95), 6), 900 + 20 * pi_ + k, WZ, sub=3, cuts=3,
                             rough=0.1, flat=gz + 1.6, moss=0)
            add(step, body, 'path')
            add(steptop, cap, 'path')

    if NIGHT and 'cover' not in SKIP:
        valley.path_garden(add, M, ground_z, pond_d, paths[0], leaf)
        if os.environ.get('WF_UNDERSTORY'):
            from rt_waterfall_understory import understory
            understory(os.environ['WF_UNDERSTORY'], add, M, ground_z)

    # ---------------------------------------------------------- rocks: groups on the shore, boulders on the banks, the cliff's foot
    shore_pts = []
    for th in np.linspace(0, 2 * math.pi, 720, endpoint=False):
        lo, hi = 0.0, 900.0
        for _ in range(30):
            m = (lo + hi) / 2
            if pond_d(POND_C[0] + m * math.cos(th), POND_C[1] + m * math.sin(th)) < 0:
                lo = m
            else:
                hi = m
        shore_pts.append((POND_C[0] + lo * math.cos(th), POND_C[1] + lo * math.sin(th), th))
    shore_pts = np.array(shore_pts)
    rng = np.random.default_rng(7)
    rmats = (rockA, rockB)

    def place_rock(c, r, seed, mat, sub=None):
        sub = sub or (4 if max(r) > 24 else 3)
        body, cap = rock(c, r, seed, WZ, sub=sub, bottom=float(ground_z(c[0], c[1])) - 30)
        # Include the moss cap in the walking surface. Leave the high
        # decorative slabs embedded in the cliff out of the play volume.
        if c[1]-r[1] < CLIFF_Y-60 and c[2]-r[2] < 72 and max(r) >= 12:
            collision.boulder(L, 'rock_%d' % seed, body, cap)
        if NIGHT and (c[2] > 50 or r[2] > 38):
            # The waterline gradient of a shore boulder stretches over a
            # cliff. Keep the unwrapped circumference but tile vertically.
            p, n, uv, tri = body
            uv[:,1] = -p[:,2]/126
            add(cliff_wet if abs(c[0]) < 168 else cliff, (p,n,uv,tri), 'crags')
        else:
            add(mat, body, 'rocks')
        add(moss, cap, 'rocks')
    if 'rocks' not in SKIP:
        k = 0
        for gi, th in enumerate(np.linspace(0.1, 2 * math.pi + 0.1, 16, endpoint=False) + rng.uniform(-0.1, 0.1, 16)):
            j = int((th % (2 * math.pi)) / (2 * math.pi) * len(shore_pts)) % len(shore_pts)
            sx, sy, _ = shore_pts[j]
            if abs(sy - BR_Y) < 100 and abs(sx) > 250:
                continue        # (the bridge's abutments)
            if sy < PY0 + 60 and -230 < sx < -60:
                continue        # (the stepping stones' start)
            if sy > PY1 - 60 and abs(sx) < FALL_X + 60:
                continue        # (the plunge)
            mat = rmats[gi % 2]
            ox, oy = (sx - POND_C[0]), (sy - POND_C[1])
            on = math.hypot(ox, oy)
            ox, oy = ox / on, oy / on
            R0 = rng.uniform(32, 50)
            place_rock((sx + ox * R0 * 0.3, sy + oy * R0 * 0.3, WZ + R0 * rng.uniform(-0.15, 0.15)),
                       (R0, R0 * rng.uniform(0.7, 0.95), R0 * rng.uniform(0.55, 0.8)), 400 + k, mat)
            k += 1
            for q in range(rng.integers(2, 6)):
                ang = rng.uniform(0, 2 * math.pi)
                dist = rng.uniform(R0 * 0.9, R0 * 1.8)
                r_ = rng.uniform(8, 24)
                cxx, cyy = sx + math.cos(ang) * dist, sy + math.sin(ang) * dist
                if in_reflection_zone(cxx, cyy) or (abs(cyy - BR_Y) < 70 and abs(cxx) > 260):
                    continue
                zc_ = max(WZ - r_ * 0.3, float(ground_z(cxx, cyy)) - r_ * 0.25)
                place_rock((cxx, cyy, zc_), (r_, r_ * rng.uniform(0.7, 1.0), r_ * rng.uniform(0.5, 0.8)), 400 + k, mat)
                k += 1
        for k, (x, y, s) in enumerate(((-560, -420, 1.4), (520, -380, 1.1), (640, 200, 1.6), (-640, 160, 1.3), (300, -620, 0.9),
                                       (-470, -260, 0.7), (460, -250, 0.6))):
            gz = float(ground_z(x, y))
            place_rock((x, y, gz + 6 * s), (60 * s, 48 * s, 42 * s), 500 + k, rmats[k % 2])
            place_rock((x + 70 * s, y - 25 * s, gz + 2), (26 * s, 22 * s, 20 * s), 520 + k, rmats[k % 2])
            place_rock((x - 55 * s, y + 30 * s, gz), (18 * s, 15 * s, 13 * s), 540 + k, rmats[(k + 1) % 2])
        for k, x in enumerate(np.arange(-1150, 1151, 150)):
            x = x + rng.uniform(-40, 40)
            if abs(x) < FALL_X + 70:
                continue
            fy = float(face_y(x, 20)) - 26
            r_ = rng.uniform(45, 85)
            place_rock((x, fy, float(ground_z(x, fy)) + r_ * 0.15), (r_, r_ * 0.7, r_ * 0.75), 600 + k, rmats[k % 2])
        for k in range(34):     # slabs standing out of the face, mostly sunk into it
            x = rng.uniform(-1250, 1250)
            if abs(x) < FALL_X + 60:
                continue
            z = rng.uniform(30, float(face_top(x)) - 25)
            r_ = rng.uniform(40, 90)
            fy = float(face_y(x, z))
            body, cap = rock((x, fy + r_ * 0.05, z), (r_, r_ * 0.4, r_ * rng.uniform(0.35, 0.6)), 800 + k, WZ, sub=3, cuts=7,
                             rough=0.22)
            add(cliff, (body[0], body[1], np.c_[body[0][:, 0] / CLIFF_UV, -body[0][:, 2] / CLIFF_UV], body[3]), 'cliff_rocks')
            add(moss, cap, 'cliff_rocks')
        # the fall's own rocks: the lip's wet flanking boulders, stones in the plunge, a ledge splitting the strands
        for k, sx in enumerate((-1, 1)):
            place_rock((sx * (FALL_X + 30), lip_y - 6, FALL_TOP - 4), (46, 40, 34), 700 + k, rockA)
            place_rock((sx * (FALL_X + 46), fall_bottom_y + 14, WZ + 2), (52, 40, 38), 710 + k, rockA)
            place_rock((sx * (FALL_X + 110), fall_bottom_y + 4, WZ - 2), (30, 26, 22), 720 + k, rockB)
        place_rock((-28, fall_bottom_y - 50, WZ - 6), (16, 13, 10), 730, rockA)
        place_rock((46, fall_bottom_y - 36, WZ - 5), (12, 10, 9), 731, rockA)
        if NIGHT:
            for k, (x, y, z, w, h) in enumerate([
                    (-194, 414, 139, 89, 180), (-296, 433, 146, 129, 147),
                    (220, 450, 153, 91, 203), (292, 440, 90, 96, 148),
                    (-126, 414, 35, 68, 68), (144, 395, 32, 55, 85),
                    (-152, 407, 61, 80, 134), (158, 422, 36, 78, 64),
                    (-94, 392, 15, 38, 33), (142, 395, 14, 38, 22),
                    (65, 487, 329, 25, 13), (-71, 484, 326, 16, 17),
                    (-117, 361, -3, 48, 34), (165, 325, 6, 44, 52)]):
                place_rock((x, y, z), (w, w*.81, h), 890+k, rockA, sub=3)
            for i, (x,y,z) in enumerate(SHELVES):
                body, cap = rock((x,y,z-19), (65,54,46), 1866+i, WZ, sub=3, rough=.19,
                                 flat=z, cuts=3, moss=0)
                body[2][:,1] = -body[0][:,2]/120
                add(cliff_wet, body, 'crags')
                add(cliff_wet, cap, 'crags')
                # Low split stones break the reflection at the two impacts.
                for j, (dx, dy, r) in enumerate(((30,-100,17), (-24,-115,12), (8,-134,8))):
                    place_rock((x+dx, y+dy, WZ-1), (r, r*.87, r*.58), 2001+i*3+j, rockA, sub=2)

    # ---------------------------------------------------------- stone lanterns: kasuga (hexagonal) and one yukimi on the shore
    lantern_parts = []
    glow_parts = []

    def kasuga(name, x, y, s, z0, power=26.0, rng_m=7.0):
        c = np.array([x, y, z0])
        q = lambda prof: [(r * s, z * s) for r, z in prof]   # noqa: E731
        lantern_parts.append(lathe(c, q([(0, 0), (24, 0), (24, 5), (20, 8), (13, 10), (0, 10.5)]), seg=6, flat=True, urep=2))
        lantern_parts.append(lathe(c, q([(7.5, 10), (7, 30), (8.8, 31), (8.8, 33), (7, 34), (6.5, 54)]), seg=16, urep=2))
        lantern_parts.append(lathe(c, q([(7, 54), (18, 58), (20, 61), (20, 64), (0, 64.2)]), seg=6, flat=True, urep=2))
        glow_parts.append(lathe(c, q([(11.5, 64), (11.5, 88)]), seg=6, flat=True, urep=6))
        for i in range(6):
            a = 2 * math.pi * i / 6
            px, py = x + math.cos(a) * 13.5 * s, y + math.sin(a) * 13.5 * s
            lantern_parts.append(member((px, py, z0 + 64 * s), (px, py, z0 + 88 * s), (math.cos(a), math.sin(a), 0), 4 * s, 4 * s,
                                        chamfer=0.6 * s, uscale=32.0))
            lantern_parts.append(lathe((x + math.cos(a) * 30.5 * s, y + math.sin(a) * 30.5 * s, z0 + 92 * s),
                                       [(0, 0), (2.6 * s, 0.6 * s), (3.4 * s, 2.6 * s), (2.4 * s, 4.6 * s), (0, 5.4 * s)], seg=8))
        lantern_parts.append(lathe(c, q([(0, 88), (16, 88), (31, 91), (30.5, 94), (22, 97.5), (10, 103), (4.5, 106), (0, 106.2)]),
                                   seg=6, flat=True, urep=2))
        lantern_parts.append(lathe(c, q([(0, 106), (4, 107), (5.8, 110), (5.2, 113), (3, 116), (1.2, 118.6), (0, 120.5)]), seg=16))
        L.collide(name, box_geom((x - 22 * s, y - 22 * s, z0), (x + 22 * s, y + 22 * s, z0 + 106 * s)))
        L.light(name + '_light', (x, y, z0 + 76 * s), (1.0, 0.66, 0.36), power * s * LAMP, rng_m, shadow=False)

    def yukimi(name, x, y, s, z0, power=20.0, rng_m=6.0):
        c = np.array([x, y, z0])
        q = lambda prof: [(r * s, z * s) for r, z in prof]   # noqa: E731
        for i in range(3):
            a = 2 * math.pi * i / 3 + 0.5
            d = np.array([math.cos(a), math.sin(a), 0])
            pts = [c + d * r * s + (0, 0, z * s) for r, z in ((9, 30), (15, 24), (20, 14), (22, 4), (22, 0))]
            lantern_parts.append(tube(pts, [3.4 * s, 3.2 * s, 3.0 * s, 3.2 * s, 3.6 * s], seg=8, urep=1, vscale=32))
        lantern_parts.append(lathe(c, q([(0, 28), (13, 28), (14, 30), (0, 30.2)]), seg=6, flat=True, urep=2))
        glow_parts.append(lathe(c, q([(11, 30), (11, 46)]), seg=6, flat=True, urep=6))
        for i in range(6):
            a = 2 * math.pi * i / 6
            px, py = x + math.cos(a) * 12.5 * s, y + math.sin(a) * 12.5 * s
            lantern_parts.append(member((px, py, z0 + 30 * s), (px, py, z0 + 46 * s), (math.cos(a), math.sin(a), 0), 3.4 * s,
                                        3.4 * s, chamfer=0.5 * s, uscale=32.0))
        lantern_parts.append(lathe(c, q([(0, 46), (14, 46), (40, 50), (39.5, 53), (28, 56), (12, 62), (5, 64), (0, 64.2)]),
                                   seg=6, flat=True, urep=3))
        lantern_parts.append(lathe(c, q([(0, 64), (3.5, 65), (5, 67.5), (4.4, 70), (2.4, 72.6), (0, 75)]), seg=16))
        L.collide(name, box_geom((x - 24 * s, y - 24 * s, z0), (x + 24 * s, y + 24 * s, z0 + 64 * s)))
        L.light(name + '_light', (x, y, z0 + 38 * s), (1.0, 0.66, 0.36), power * s * LAMP, rng_m, shadow=False)
    for k, (x, y, s) in enumerate(((-381, -281, 1.0), (345, -248, 1.0), (-285, 294, .88), (274, 312, .73),
                                   (-319, -402, 0.68), (47, -437, .72), (-365, -645, .96), (-96, -859, 1.1))):
        kasuga('lantern%d' % k, x, y, s, float(ground_z(x, y)) - 1)
    hx, hy, hs = HERO_LANTERN
    if 'hero' not in SKIP:
        body, cap = rock((hx, hy, -16), (30, 26, 18), 610, WZ, sub=4, cuts=3, rough=0.08, flat=1.0, moss=0)
        add(step, body, 'steps')
        add(steptop, cap, 'steps')
        kasuga('hero_lantern', hx, hy, hs, 1.0, power=60.0, rng_m=6.0)
    # the yukimi on a shore rock east of the pond
    ysx, ysy = 300, -110
    body, cap = rock((ysx, ysy, -14), (34, 30, 18), 620, WZ, sub=4, cuts=3, rough=0.08, flat=2.0, moss=0)
    add(step, body, 'steps')
    add(steptop, cap, 'steps')
    yukimi('yukimi', ysx, ysy, 1.0, 2.0)
    # toro nagashi (night, 11.19): small paper lanterns afloat, open at the top (the renderer's r_rtTestCandles puts a
    # flickering flame light just over each: TORO_LIGHT_Z), on wooden rafts
    if NIGHT:
        # (v4, 11.20: one mesh at its own origin, placed by nine nodes: the renderer moves each placement on its drift,
        # maps/<map>.xdrf, written beside it)
        z0 = WZ - 0.6
        wood = [lathe((0, 0, z0), [(0, 0), (9.5, 0), (9.5, 1.6), (0, 1.7)], seg=4, flat=True)]
        walls = lathe((0, 0, z0), [(6.4, 1.6), (6.4, 11.4)], seg=4, flat=True)
        for k in range(4):
            a = k * math.pi / 2       # (a flat lathe's corners: at its angles, the profile's radius out)
            cx, cy = math.cos(a) * 6.4, math.sin(a) * 6.4
            wood.append(member((cx, cy, z0 + 1.6), (cx, cy, z0 + 12.0), (math.cos(a), math.sin(a), 0), 1.3, 1.3,
                               chamfer=0.2, uscale=32.0))
        wood = merge(*wood)
        prims = []
        for (P_, N_, U_, T_), m_ in ((wood, deck), (walls, paper)):
            prims.append(dict(position=q2g(P_).astype(np.float32), normal=q2g_n(N_).astype(np.float32),
                              uv=np.asarray(U_, np.float32), indices=np.asarray(T_, np.uint32), material=m_))
        tmesh = L.w.mesh('toro', prims)
        for k, (tx, ty, ta) in enumerate(TORO):
            if pond:
                pond.floater((tx, ty, 0), 0, k*.72, TORO_WANDER[k], current.RAFTS.get(k))
            Rq = np.eye(4)
            Rq[:3, :3] = [[math.cos(ta), -math.sin(ta), 0], [math.sin(ta), math.cos(ta), 0], [0, 0, 1]]
            Rq[:3, 3] = (tx, ty, 0.0)
            Mg = np.eye(4)
            Mg[:3, :3] = PT @ Rq[:3, :3] @ PT.T
            Mg[:3, 3] = PT @ Rq[:3, 3] / UPM_G
            L.w.node('toro_%d' % k, mesh=tmesh, matrix=Mg)
    add(lstone, merge(*lantern_parts), 'lanterns')
    L.render('lantern_glow', merge(*glow_parts), paper)

    # ---------------------------------------------------------- trees: Japanese maples, black pines, a far ring of pines
    trunks_m, trunks_p, cards_m, cards_m2, cards_p = [], [], [], [], []

    def leaf_card(lst, c, size, rng, tilt=0.6):
        yaw = rng.uniform(0, 2 * math.pi)
        tl = rng.uniform(-tilt, tilt)
        a = np.array([math.cos(yaw), math.sin(yaw), 0.0]) * size
        b = np.array([-math.sin(yaw) * math.cos(tl), math.cos(yaw) * math.cos(tl), math.sin(tl)]) * size
        lst.append(card(c, a, b))

    def branch(p0, d, length, r0, depth, rng, tips, trunks, spread, droop):
        pts, rad = [np.asarray(p0, float)], [r0]
        d = np.asarray(d, float) / np.linalg.norm(d)
        bend = rng.normal(size=3) * 0.25
        for k in range(1, 6):
            t = k / 5
            dd = d + bend * t + np.array([0, 0, -droop * t * t])
            dd /= np.linalg.norm(dd)
            pts.append(pts[-1] + dd * length / 5)
            rad.append(r0 * (1 - 0.55 * t))
        trunks.append(tube(pts, rad, seg=8 if r0 > 3 else 6, urep=1, vscale=48.0))
        end, dend = pts[-1], (pts[-1] - pts[-2]) / np.linalg.norm(pts[-1] - pts[-2])
        if depth == 0:
            tips.append((end, dend))
            return
        nb = rng.integers(2, 4)
        for q in range(nb):
            yaw = rng.uniform(0, 2 * math.pi)
            side = np.array([math.cos(yaw), math.sin(yaw), 0])
            nd = dend * (1 - spread) + side * spread
            nd[2] = max(nd[2], -0.1)
            branch(end, nd, length * rng.uniform(0.6, 0.78), rad[-1] * 0.85, depth - 1, rng, tips, trunks, spread, droop)
            if q == 0 and depth == 1:
                tips.append((pts[3], dend))

    def maple_tree(x, y, z, h, seed, gold=False):
        rng = np.random.default_rng(seed)
        tips = []
        lean = rng.normal(size=2) * 0.15
        tr = [np.array([x, y, z - 4])]
        for k in range(1, 5):
            tr.append(tr[-1] + np.array([lean[0], lean[1], 1.0]) * h * 0.36 / 4 + np.r_[rng.normal(size=2) * 2, 0])
        trunks_m.append(tube(tr, [h * 0.05, h * 0.04, h * 0.034, h * 0.03, h * 0.026], seg=10, vscale=64.0))
        for q in range(rng.integers(3, 5)):
            yaw = 2 * math.pi * q / 4 + rng.uniform(-0.4, 0.4)
            d = np.array([math.cos(yaw) * 0.7, math.sin(yaw) * 0.7, 0.75])
            branch(tr[-1], d, h * 0.34, h * 0.024, 2, rng, tips, trunks_m, 0.55, 0.25)
        lst = cards_m2 if gold else cards_m
        for p, d in tips:
            for q in range(3):
                c = p + rng.normal(size=3) * np.array([h * 0.07, h * 0.07, h * 0.03]) + (0, 0, h * 0.02)
                leaf_card(lst, c, rng.uniform(0.13, 0.18) * h, rng)

    def pine_tree(x, y, z, h, seed):
        rng = np.random.default_rng(seed)
        tips = []
        yaw = rng.uniform(0, 2 * math.pi)
        lean = np.array([math.cos(yaw), math.sin(yaw), 0])
        tr = [np.array([x, y, z - 4])]
        for k in range(1, 9):
            t = k / 8
            tr.append(tr[-1] + (lean * (0.45 - 0.7 * t) + np.array([0, 0, 1.0])) * h / 8)
        trunks_p.append(tube(tr, list(np.linspace(h * 0.05, h * 0.016, 9)), seg=10, vscale=64.0))
        for k in range(3, 9):
            for q in range(2 if k < 8 else 1):
                a = rng.uniform(0, 2 * math.pi)
                d = np.array([math.cos(a), math.sin(a), rng.uniform(-0.05, 0.2)])
                ln = h * (0.42 - 0.035 * k) * rng.uniform(0.8, 1.1)
                branch(tr[k], d, ln, h * 0.012, 0, rng, tips, trunks_p, 0.0, 0.15)
        tips.append((tr[-1], np.array([0, 0, 1.0])))
        for p, d in tips:
            pr = h * rng.uniform(0.11, 0.15)
            for q in range(3):
                c = p + np.r_[rng.normal(size=2) * pr * 0.4, rng.uniform(-0.3, 0.6) * pr * 0.3]
                leaf_card(cards_p, c, pr * rng.uniform(0.8, 1.05), rng, tilt=0.35)
            for q in range(2):
                c = p + np.r_[rng.normal(size=2) * pr * 0.35, rng.uniform(0.0, 0.5) * pr * 0.3]
                leaf_card(cards_p, c, pr * rng.uniform(0.55, 0.75), rng, tilt=1.1)
    if 'trees' not in SKIP:
        if NIGHT:
            valley.skyline(add, M, top_z, ground_z)
            valley.maples(add, M, ground_z, top_z)
        for k, (x, y, kd, h, gold) in enumerate(((-600, -120, 'm', 230, False), (560, -60, 'm', 200, True), (-440, 360, 'm', 190, False),
                                                 (430, -200, 'm', 230, False), (400, 250, 'm', 200, False), (900, -520, 'm', 210, True),
                                                 (420, 420, 'p', 260, False), (-860, 300, 'p', 320, False), (820, 120, 'p', 300, False),
                                                 (700, -300, 'p', 280, False), (-760, -380, 'p', 260, False))):
            if NIGHT and kd == 'm' and k != 5:
                continue
            z = float(ground_z(x, y))
            (maple_tree if kd == 'm' else pine_tree)(x, y, z, h, 3000 + k, *(([gold]) if kd == 'm' else []))
        for k, (x, s_, kd, h) in enumerate(((-300, 240, 'p', 280), (-640, 300, 'm', 220), (260, 180, 'm', 210), (620, 360, 'p', 300),
                                            (-60, 440, 'p', 340), (180, 360, 'm', 210), (-1000, 200, 'p', 300), (1000, 260, 'p', 320))):
            if NIGHT and k not in (3, 6, 7):
                continue
            y = float(face_y(x, face_top(x))) + 14 + s_
            z = float(top_z(x, y))
            if kd == 'm':
                maple_tree(x, y, z, h, 3100 + k, gold=k % 2 == 1)
            else:
                pine_tree(x, y, z, h, 3100 + k)
        rng = np.random.default_rng(91)
        for k in range(26):      # the far ring on the hills: simple tiered pines
            a = rng.uniform(-0.15, 1.15) * math.pi + math.pi
            x = math.cos(a) * rng.uniform(1150, 1450)
            y = -120 + math.sin(a) * rng.uniform(1100, 1350)
            if y > CLIFF_Y - 100:
                continue
            z = float(ground_z(x, y))
            h = rng.uniform(260, 380)
            trunks_p.append(tube([np.array([x, y, z - 4]), np.array([x, y, z + h * 0.9])], [h * 0.03, h * 0.01], seg=6))
            for t in np.linspace(0.25, 0.95, 5):
                pr = h * 0.22 * (1.15 - t)
                for q in range(3):
                    leaf_card(cards_p, (x + rng.normal() * pr * 0.3, y + rng.normal() * pr * 0.3, z + h * t), pr, rng, tilt=1.2)
    add(bark_m, merge(*trunks_m) if trunks_m else None, 'trunks')
    add(bark_p, merge(*trunks_p) if trunks_p else None, 'trunks')
    for nm, lst, mat in (('maple_cards', cards_m, maple), ('maple_gold_cards', cards_m2, maple2), ('pine_cards', cards_p, pine)):
        if lst:
            L.render(nm, merge(*lst), mat)

    # ---------------------------------------------------------- ground cover: ferns, grass, irises, lilies, leaves, koi
    rng = np.random.default_rng(71)
    ferns, tufts, irises, leaves = [], [], [], []

    def fern_at(x, y, z, size):
        n = rng.integers(6, 9)
        for q in range(n):
            a = 2 * math.pi * q / n + rng.uniform(-0.3, 0.3)
            d = np.array([math.cos(a), math.sin(a), 0])
            side = np.array([-d[1], d[0], 0]) * size * 0.22
            p0 = np.array([x, y, z])
            p1 = p0 + d * size * 0.35 + (0, 0, size * 0.5)
            p2 = p1 + d * size * 0.6 + (0, 0, -size * 0.05)
            for (pa, pb, va, vb) in ((p0, p1, 1.0, 0.45), (p1, p2, 0.45, 0.0)):
                P_ = [pa - side * 0.6, pa + side * 0.6, pb + side, pb - side]
                g = mesh(P_, [np.cross(pb - pa, side) / max(np.linalg.norm(np.cross(pb - pa, side)), 1e-6)] * 4,
                         [(0, va), (1, va), (1, vb), (0, vb)], [(0, 1, 2), (0, 2, 3)])
                ferns.append(g)

    def cross(lst, c, h, w, yaw):
        for a in (yaw, yaw + math.pi / 2):
            u = np.array([math.cos(a), math.sin(a), 0.0]) * w
            lst.append(card(np.asarray(c, float) + (0, 0, h / 2), u, (0, 0, h / 2)))
    if 'cover' not in SKIP:
        for k in range(110):       # ferns: the cliff's foot, round the bank rocks, by the abutments
            m_ = rng.random()
            if m_ < 0.45:
                x = rng.uniform(-1100, 1100)
                if abs(x) < FALL_X + 60:
                    continue
                y = float(face_y(x, 10)) - rng.uniform(20, 90)
            elif m_ < 0.75:
                j = rng.integers(len(shore_pts))
                sx, sy, th = shore_pts[j]
                dd = rng.uniform(25, 90)
                x, y = sx + math.cos(th) * dd, sy + math.sin(th) * dd
                if (abs(y - BR_Y) < 80 and abs(x) < 500) or (sy < PY0 + 40 and -220 < sx < -100):
                    continue
            else:
                sg = rng.choice((-1, 1))
                x, y = sg * rng.uniform(360, 460), BR_Y + rng.choice((-1, 1)) * rng.uniform(70, 110)
            if pond_d(x, y) < 12:
                continue
            fern_at(x, y, float(ground_z(x, y)) - 1, rng.uniform(26, 44))
        for _ in range(520):
            x, y = rng.uniform(-1250, 1250), rng.uniform(-1250, CLIFF_Y - 40)
            d = float(pond_d(x, y))
            if d < 10 or y > float(face_y(x, 10)) - 30:
                continue
            if rng.random() > math.exp(-d / 160.0):
                continue
            if abs(y - BR_Y) < 70 and abs(x) < 500:
                continue
            cross(tufts, (x, y, float(ground_z(x, y)) - 1), rng.uniform(10, 20), rng.uniform(9, 15), rng.uniform(0, math.pi))
        for j in rng.choice(len(shore_pts), 70, replace=False):
            sx, sy, th = shore_pts[j]
            if (abs(sy - BR_Y) < 80 and abs(sx) > 250) or (sy < PY0 + 50 and -230 < sx < -60) or \
                    (sy > PY1 - 70 and abs(sx) < FALL_X + 80) or in_reflection_zone(sx, sy):
                continue
            dd = rng.uniform(-14, 6)
            cross(irises, (sx + math.cos(th) * dd, sy + math.sin(th) * dd, WZ - 2), rng.uniform(30, 48), rng.uniform(10, 15),
                  rng.uniform(0, math.pi))
        def moor(origin, pieces, radius):
            pond_instance(L, 'lily_%d' % len(pond.lines), origin, pieces)
            pond.floater(origin, 5, pond.rng.uniform(0, math.tau), radius)

        rafts = [(x, y, r+10) for (x, y, _), r in zip(TORO, TORO_WANDER)] if NIGHT else []
        occupied = build_lilies(add, M, WZ, pond_d, in_reflection_zone, rafts, moor=moor if pond else None)

        def maple(x, y, a, size, lane=None):
            u = np.array([math.cos(a), math.sin(a), 0.0])*size
            v = np.array([-math.sin(a), math.cos(a), 0.0])*size
            geom = card((x, y, WZ + .40), u, v)
            if pond:
                origin = (x,y,WZ)
                pond_instance(L, 'skimming_leaf_%d' % len(pond.lines), origin, [(leaf,geom)])
                pond.floater(origin, 6, a, 10, lane)
            else:
                leaves.append(geom)

        for _ in range(60):
            x, y = rng.uniform(PX0 + 20, PX1 - 20), rng.uniform(PY0 + 20, PY1 - 40)
            if pond_d(x, y) > -10 or in_reflection_zone(x, y):
                continue
            a = rng.uniform(0, 2 * math.pi)
            if pond:
                if y > 172 or any(math.hypot(x-a0,y-b0) < r+13 for a0,b0,r in occupied+rafts):
                    continue
                maple(x, y, a, pond.rng.uniform(3.8,6.3))
            elif not FALL4 or y < 260 or abs(x) > 199:
                maple(x, y, a, 6.0)
        if pond:
            # Distinct inner and outer lanes on the far side of the bridge.
            for i, radii in enumerate(((.31,.40), (.28,.39), (.63,.98), (.54,.96))):
                for j, r in enumerate(radii):
                    phase = 1.7*i+2.3*j+.7
                    lane = (i,r,phase)
                    cx,cy,rx,ry,_,_,shear = current.EDDIES[i]
                    y = cy + r*ry*math.sin(phase)
                    x = cx + r*rx*math.cos(phase) + shear*(y-cy)
                    maple(x, y, phase, pond.rng.uniform(3.3,5.7), lane)
    swim_lines = build_swimmers(L, M, pond) if 'koi' not in SKIP else []
    for nm, lst, mat in (('ferns', ferns, fern), ('grass_tufts', tufts, tuft), ('irises', irises, iris),
                         ('pond_leaves', leaves, leaf)):
        if lst:
            L.render(nm, merge(*lst), mat)

    if NIGHT:
        bell_tracks, cues = furin.build(L, add, pond_instance, float(ground_z(47, -437)), float(arc_z(-152)))
        furin.speakers(L, pool)

    # the merged groups: one node per (group, material)
    for (key, mat), gs in groups.items():
        L.render('%s_%d' % (key or 'part', mat), merge(*gs), mat)

    # The path frames the whole garden. Keep the old stone shot accessible for comparisons.
    if NIGHT:
        L.spawn('spawn_path', (-124, -615, 30), 80)
    else:
        L.spawn('spawn_stone', (TIFA_STONE[0], TIFA_STONE[1], 30), 270)
    for k, (lo, hi) in enumerate((((G0[0] - 32, G0[1] - 32, -64), (G1[0] + 32, G0[1], 1200)),
                                  ((G0[0] - 32, G0[1], -64), (G0[0], 1300, 1200)),
                                  ((G1[0], G0[1], -64), (G1[0] + 32, 1300, 1200)),
                                  ((G0[0] - 32, 1300, -64), (G1[0] + 32, 1332, 1200)))):
        L.collide('clip%d' % k, box_geom(lo, hi), contents=('playerclip',))

    out.mkdir(parents=True, exist_ok=True)
    glb = out / (MAP + '.glb')
    L.w.save(str(glb), extras={'levelport': {'units_per_metre': UPM, 'source': 'xenjk rt_waterfall (generated)',
                                             'worldspawn': {'message': 'RT Waterfall'}}})
    # Remap the soft layers' glTF indices to scene order in add_flow.
    soft = [i for i, m in enumerate(L.w.doc['materials']) if m.get('name') in SOFT_CARDS]
    (out / (MAP + '.xenv')).write_text((XENV_NIGHT if NIGHT else XENV)
                                       + 'r_sceneBlendCoarseMaterials %s\n' % ' '.join(map(str, soft)), encoding='ascii')
    if swim_lines and not NIGHT:
        (out / (MAP + '.xdrf')).write_text('\n'.join(['xdrf 1'] + swim_lines) + '\n', encoding='ascii')
    if NIGHT:
        # the toro nagashi's drifts (the renderer's maps/<map>.xdrf: origin, wander, period s, bob, spin rad/s, phase)
        lines = ['xdrf 1']
        if pond:
            lines.extend(pond.lines)
        else:
            rng = np.random.default_rng(29)
            for k, (tx, ty, ta) in enumerate(TORO):
                lines.append('%g %g 0 %.1f %.1f 0.35 %.3f %.3f' % (tx, ty, TORO_WANDER[k], rng.uniform(55, 85),
                                                               rng.uniform(0.015, 0.045) * (1 if k % 2 else -1), rng.uniform(0, 6.28)))
        lines.extend(swim_lines)
        lines.extend(bell_tracks)
        (out / (MAP + '.signals')).write_text('\n'.join(cues) + '\n', encoding='ascii')
        (out / (MAP + '.xdrf')).write_text('\n'.join(lines) + '\n', encoding='ascii')
        candles = ' '.join('%g %g %g' % (x, y, TORO_LIGHT_Z) for x, y, _ in TORO)
        (out / 'candles.txt').write_text(candles + '\n', encoding='ascii')
        # the toro's flames in the map's own environment (the renderer's r_rtTestCandles, a look value)
        with open(out / (MAP + '.xenv'), 'a', encoding='ascii') as f:
            f.write('r_rtTestCandles %s\n' % candles)
    (out / 'cameras.json').write_text(json.dumps(CAMERAS, indent=1), encoding='utf-8')
    if FALLCOL:
        (out / 'impacts.json').write_text(json.dumps(pool + ledges), encoding='ascii')
        np.savez_compressed(out / 'fallcol.npz', pos=np.concatenate([p for p, _ in FALLCOL]),
                            col=np.clip(np.round(np.concatenate([c for _, c in FALLCOL])), 0, 255).astype(np.uint8))
    tris = sum(len(g[3]) for gs in groups.values() for g in gs)
    print('wrote', glb, '(%d merged triangles in %d groups)' % (tris, len(groups)))


SHELVES = ((-128, 405, 181), (132, 409, 102))


def fall_foot(lip_y):
    return lip_y - 2.8 - 3.4 * math.sqrt(FALL_TOP-2.8-(WZ-2.0))


def build_fall4(L, M, pbr, add, lip_y, impacts):
    """v4's waterfall (11.20): the water runs over a rounded lip and falls on a ballistic curve; an opaque body of a few
    broad, bulging ropes (the trace sees it: the pond mirrors it, it takes the traced light), two translucent layers in
    front at their own speeds, every layer flow-scrolled with a second layer of its own (scene.frag -8 md.w) and coloured
    per vertex (FALLCOL -> add_flow's stream: r its aeration, clear and dark over the lip to white below; a its opacity);
    a whitewater skirt and churning foam where it lands, spray and mist rising. Returns the fall's foot (y)"""
    BL = dict(alpha='BLEND', double_sided=True)
    # v5 (11.22): 1024 x 4096 strand textures (fall_flow5) and lace foam (foam5) for close views
    body = pbr('wf_fall_core', 'fall5b-body', lambda: A.fall_flow5(1024, 4096, 341))
    sheet1 = pbr('wf_fall', 'fall5b-s1', lambda: A.fall_flow5(1024, 4096, 343, sheet=True), **BL)
    sheet2 = pbr('wf_fall2', 'fall5b-s2', lambda: A.fall_flow5(1024, 4096, 347, sheet=True, density=0.75), **BL)
    splash = pbr('wf_splash', 'plume512_2', plunge.whitewater, **BL)
    L.w.doc['materials'][splash]['emissiveFactor'] = [.20, .33, .39]
    T0, Z1 = FALL_TOP, WZ - 2.0
    # the path down the middle (y, z): the stream's surface, the rounded lip, then a parabola (y = lip - 4 - k sqrt(drop))
    pts = [(lip_y + 44, T0 + 1.5), (lip_y + 22, T0 + 1.5), (lip_y + 9, T0 + 1.4), (lip_y + 3, T0 + 0.9),
           (lip_y - 0.5, T0 - 0.6), (lip_y - 2.8, T0 - 2.8)]
    n = 34
    for k in range(1, n + 1):
        t = k / n
        z = (T0 - 2.8) + (Z1 - (T0 - 2.8)) * t
        pts.append((lip_y - 2.8 - 3.4 * math.sqrt(max(T0 - 2.8 - z, 0.0)), z))
    fp = np.array(pts)
    fl = np.r_[0, np.cumsum(np.linalg.norm(np.diff(fp, axis=0), axis=1))]
    tt = np.clip((T0 - fp[:, 1]) / (T0 - Z1), 0, 1)       # the drop's share (0 over the lip)
    nrms = []
    for j in range(len(fp)):
        tg = fp[min(j + 1, len(fp) - 1)] - fp[max(j - 1, 0)]
        nv = np.array([0.0, -tg[1], tg[0]])
        nv /= np.linalg.norm(nv)
        if nv[1] > 0 or (abs(nv[1]) < 1e-6 and nv[2] < 0):
            nv = -nv
        nrms.append(nv)
    rng = np.random.default_rng(41)

    def layer(x0, x1, off, vscale, cols, bulge, seed, alpha_edges, aer_bias=0.0, sway=3.0, ripple=0.0, u0=0.0, edge_pow=3):
        """one rope or sheet between x0 and x1 down the path, off out from the body, bulging toward the eye"""
        P, N, U, T, CO = [], [], [], [], []
        r2 = np.random.default_rng(seed)
        ph, ph2 = r2.uniform(0, 6.28, 2)
        for j, ((y, z), ln) in enumerate(zip(fp, fl)):
            t = tt[j]
            mid, half = (x0 + x1) / 2, (x1 - x0) / 2 * (1 + 0.2 * t)
            mid += sway * math.sin(t * 4.5 + ph) * t
            nv = nrms[j]
            for i in range(cols):
                f = i / (cols - 1)
                x = mid - half + 2 * half * f
                bul = math.sin(f * math.pi) * bulge * (1 + 0.5 * t) + ripple * math.sin(x / 9.0 + ph2 + 3 * t) * t
                P.append(np.array([x, y, z]) + nv * (off + bul))
                N.append(nv)
                U.append((x / 90.0 + u0, ln / vscale))
                edge = 1.0 - math.sin(f * math.pi)          # 0 in the middle, 1 at its sides
                nz = A.fbm_pts(np.array([[x / 40.0, t * 6.0]]), seed + 7, 3)[0]
                aer = A.sstep(0.03, 0.32, t) * (0.7 + 0.45 * nz) + 0.45 * edge * A.sstep(0.02, 0.15, t) + aer_bias
                a = 1.0
                if alpha_edges:
                    a = (1 - edge ** edge_pow) * A.sstep(0.0, 0.05, t) * A.sstep(1.0, 0.97, t)   # (v5: into the skirt, not faded above it)
                CO.append((min(max(aer, 0.0), 1.0) * 255, 0, 0, a * 255))
        for j in range(len(fp) - 1):
            for i in range(cols - 1):
                a_ = j * cols + i
                T += [(a_, a_ + 1, a_ + cols), (a_ + 1, a_ + cols + 1, a_ + cols)]
        g = A.mesh(P, N, U, T)
        FALLCOL.append((np.asarray(g[0], float), np.asarray(CO, float)))
        return g
    # the body: broad ropes, narrow gaps (the wet rock in them)
    ropes, x = [], -FALL_X * 1.0
    while x < FALL_X:
        w = rng.uniform(28, 52)
        ropes.append((x, min(x + w, FALL_X)))
        x += w + rng.uniform(1.0, 4.0)
    parts = [layer(x0, x1, 0.0, 300.0, 9, 3.5, 100 + k, False, sway=2.5) for k, (x0, x1) in enumerate(ropes)]

    # The outer braids hit shelves of rock and fan out on a second arc.
    # Follow distance along that arc for the texture so foam travels across
    # the shelf before spilling down its face.
    def spill(x, y, z, width, drop, drift, reach, seed, veil, shelf):
        rand = np.random.default_rng(seed)
        t, u = np.meshgrid(np.linspace(0, 1, 22), np.linspace(-1, 1, 7), indexing='ij')
        f = u*.5*width
        phase = rand.uniform(0, 6.28)
        fold = np.sin(5*u+phase+t)*1.6 + np.sin(12*u+phase-4*t)
        # Feed the shelf from behind the upper stream's impact and spill
        # over its front lip. A short run across the rock joins both drops.
        s = np.maximum(0, (t-.35)/.65) if shelf else t
        run = np.minimum(t/.35, 1)*48 if shelf else 0
        X = x + drift*s + f*(1+.51*s*s) + fold*.72
        Y = y - run - reach*s + fold - 3.2*veil - 3*(1-u*u)
        Z = z - drop*s*s + 1.2*veil - .05*run
        length = np.r_[0, np.cumsum(np.hypot(np.diff(Y[:,3]), np.diff(Z[:,3])))]
        P, UV, T = A.grid_mesh(X, Y, Z, f/49 + seed*.048, np.broadcast_to(length[:,None]/160, u.shape))
        T = T[:,::-1]
        alpha = 1-u**6 if veil else np.ones_like(t)
        aeration = np.clip(.62 + .36*t + .08*fold, 0, 1)
        FALLCOL.append((P, np.c_[aeration.ravel(), t.ravel()*0, t.ravel()*0, alpha.ravel()]*255))
        return P, A.smooth_normals(P,T), UV, T

    spill_sheets = []
    if NIGHT:
        for i, (x,y,z) in enumerate(SHELVES):
            sign = -1 if i == 0 else 1
            upper = (sign*82, 487, T0+1, 18, T0-z+5, sign*32, 487-y+26)
            lower = (x-sign*11, y-12, z+4, 23, z+16, sign*8, 39)
            for j, args in enumerate([upper, lower]):
                parts.append(spill(*args, 911+i*2+j, 0, j))
                spill_sheets.append(spill(*args, 911+i*2+j, 1, j))
            for j, dx in enumerate([-15, -12, 13]):
                spill_sheets.append(spill(lower[0]+dx, y-12, z+4, 7, z+16,
                                          dx*.6, 35+j*4, 922+i*4+j, 1, True))
    L.render('fall_body', merge(*parts), body)
    # the two translucent layers: the near one the whole width, the far-out one a little narrower and faster
    L.render('fall_sheet', layer(-FALL_X * 1.06, FALL_X * 1.06, 4.0, 260.0, 40, 1.5, 201, True, 0.1, sway=2.0, ripple=1.6), sheet1)
    L.render('fall_sheet2', layer(-FALL_X * 0.95, FALL_X * 0.95, 7.5, 220.0, 34, 2.5, 202, True, 0.2, sway=4.0, ripple=2.4), sheet2)
    # v5 (11.22): the edges torn into strands: narrow ropes of the far sheet's water peeling off both sides, swaying
    # more, out from the face, whiter (the edges aerate first): the fall's silhouette breaks up instead of ending in a fade
    st, srng = [], np.random.default_rng(57)     # (its own draws: the spray and mist below stay where v4 put them)
    for side in (-1, 1):
        for k in range(5):
            xc = side * FALL_X * srng.uniform(0.9, 1.14)
            w = srng.uniform(3.0, 7.0)
            st.append(layer(xc - w, xc + w, srng.uniform(5.0, 11.0), srng.uniform(170.0, 240.0), 4, 1.2, 300 + 10 * k + side, True,
                            0.3, sway=srng.uniform(3.0, 7.0), u0=srng.uniform(0, 1), edge_pow=1.5))
    L.render('fall_strands', merge(*st, *spill_sheets), sheet2)
    fby = float(fp[-1, 0])
    # Airborne droplets and mist are emitted from these same footprints in add_flow.
    # The water itself carries the travelling foam and waves.
    plunge.crests(L, splash, FALLCOL, impacts)
    # (night) the fall lit from below, as a garden lights one: two lamps hidden behind the plunge's stones, aimed by
    # their place at the falling water (point lights; scene lights, traced and rastered alike)
    if NIGHT:
        for k, (lx, ly) in enumerate(((-30, fby - 42), (44, fby - 28))):
            L.light('fall_uplight%d' % k, (lx, ly, WZ + 5), (0.35, 0.84, 1), FALL_LIGHT*.8, 7.0, shadow=True)
        L.light('fall_rim', (-38, fby-28, 242), (.38, .78, 1), 58, 7, shadow=False)
        L.light('west_shelf', (-111,278,138), (.46, .76, 1), 29, 4, shadow=False)
        L.light('east_shelf', (126,266,79), (.32, .83, 1), 21, 4.5, shadow=False)
    return fby


def giboshi(c, s):
    """the onion-shaped bronze finial on a railing's end post"""
    prof = [(0, 0), (6.6, 0), (6.8, 1.2), (6.8, 3), (4.6, 3.6), (4.2, 6), (5.8, 7), (7.8, 9.2), (8.8, 12), (8.5, 15),
            (6.8, 18.2), (4.2, 21), (2.2, 23.4), (1.1, 25.4), (0.6, 27), (0, 28.6)]
    return lathe(c, [(r * s, z * s) for r, z in prof], seg=20, urep=2)


def ripple_normal(size=256, s=0.012):
    """a calm pond's tiling ripple normal map (OpenGL convention): crossing waves"""
    y, x = np.mgrid[0:size, 0:size] / size * 2 * math.pi
    dx = np.zeros((size, size))
    dy = np.zeros_like(dx)
    for (kx, ky, a) in ((3, 1, 1.0), (-2, 4, 0.7), (5, -3, 0.4), (1, 7, 0.3), (-7, -2, 0.25)):
        ph = kx * x + ky * y
        dx += a * kx * np.cos(ph)
        dy += a * ky * np.cos(ph)
    n = np.dstack([-dx * s, -dy * s, np.ones_like(dx)])
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return A.png((n + 1) * 127.5)


# dusk: a low warm sun from the south-west (over the camera's left shoulder: the cliff, the waterfall and the bridge lit
# warm from the side, long shadows to the north-east), an orange horizon over a deep blue zenith, a little warm haze
XENV = """xenv 1
# rt_waterfall (tools/levelport/rt_waterfall.py): dusk, the sun low in the south-south-west (yaw 240: behind the
# camera's left shoulder, on Tifa's face and the bridge's south side)
time day
sun 1 0.62 0.36 80 240 14
r_sceneSun 2.2
r_sceneAmbient 0.17 0.17 0.24
r_sceneSky 1
r_sceneSkyZenith 0.10 0.14 0.34
r_sceneSkyHorizon 0.98 0.54 0.30
r_sceneSkyGround 0.10 0.09 0.08
r_sceneFog 196 146 120
r_sceneFogDensity 0.0007
r_sceneExposure 1.35
r_sceneCharSun 1
r_sceneWet 0
r_sceneAO 1
r_sceneBounce 1
r_sceneWaterScene 1
r_sceneSsrGlossy 0.5
# a still, dark pond mirrors strongly (the water's reflection 2.5 x its Fresnel: at 1 her mirrored figure was 3 % of her)
r_sceneWaterReflect 2.5
"""

# night (WF_NIGHT, 11.19): a cool moon high in the north-east (behind the cliff's east wing: a rim on the bridge and
# the trees, the pond dark), a deep blue sky, little ambient, so the dynamic lights (a saber, the toro nagashi's flames,
# fireflies) and the dimmed stone lanterns carry the scene
XENV_NIGHT = """xenv 1
# rt_waterfall (tools/levelport/rt_waterfall.py, WF_NIGHT 1): night, a cool moon high in the north-east
time day
sun 0.54 0.79 1 80 68 36
r_sceneSun 0.72
r_sceneAmbient 0.032 0.066 0.119
r_sceneLightScale 0.072
r_sceneSky 1
r_sceneSkyZenith 0.002 0.005 0.028
r_sceneSkyHorizon 0.044 0.104 0.189
r_sceneSkyCurve 3.7
r_sceneSkySun 0
r_sceneSkyGlow 0.014 0.048 0.088 18
r_sceneClouds 0.34
r_sceneCloudLight 0.14
r_sceneCloudScale 1.45
r_sceneSkyGround 0.010 0.010 0.012
r_sceneFog 41 94 145
r_sceneFogDensity 0.010
r_sceneFogStart 7
r_sceneFogHeight 10
r_sceneFogFarDensity 27 2.5
r_sceneFogMax 0.88
r_sceneFogFar 75
r_sceneFogLight 1.42
r_sceneExposure 1.8
r_sceneCharSun 1
r_sceneWet 0
r_sceneAO 1
r_sceneBounce 1
r_sceneWaterScene 1
r_sceneSsrGlossy 0.5
r_sceneWaterReflect 2.5
# (11.22) the traced paths one pixel in four, by turns (checked here; other scenes leave it off); the saber's cast light
# softer and whiter (its blue washed the stones beside her)
r_rtShadeSparse 1
r_sceneSaberLight 0.3 0.25
# (2026-12-19, the look every comparison since 11.20 was shot with) the game's dynamic lights dim beside the moonlit
# scene; the fireflies over the pond's west and east banks (their glow sprite in the scene's pack, shaders/rt_waterfall.shader)
r_sceneDlights 4
r_rtTestCandleLight 44 0.9 0.45 0.15
r_rtTestFireflies -36 -95 44 355 313 40 78 9
r_rtTestFireflyLight 29 1 0.87 0.25
r_rtTestFireflyShader rt_waterfall/firefly
"""

# soft cards shaded once per 2 x 2 pixels (r_sceneBlendCoarse, the .xenv's r_sceneBlendCoarseMaterials)
SOFT_CARDS = ('wf_mist', 'wf_spray', 'wf_fall2', 'wf_fall')

# the waterfall's flow (scene.frag -8, Scene_LoadW3Blend record kind 3): scroll (tiles a second, u v), tiling (u v),
# the sheet's opacity
FLOW = {'wf_fall': (0.0, -0.9, 1.0, 1.0, 0.9), 'wf_fall2': (0.02, -1.35, 1.0, 1.0, 0.75),
        'wf_foam': (0.05, -0.12, 1.0, 1.0, 0.8), 'wf_mist': (0.01, 0.05, 1.0, 1.0, 0.7)}
# v4 (11.20): + the aerated layers' second layer (tiling u, v and speed as multiples of the first's, its weight): the
# renderer's -8 md.w, which also takes the vertex colours (add_flow's stream)
FLOW4 = {'wf_fall_core': (0.0, -1.15, 1.0, 1.0, 1.0, (1.7, 0.6, 1.4, 0.4)),
         'wf_fall': (0.0, -1.55, 1.0, 1.0, 0.85, (1.4, 0.75, 1.3, 0.5)),
         'wf_fall2': (0.012, -2.05, 1.0, 1.0, 0.6, (1.8, 0.55, 1.2, 0.45)),
         'wf_foam': (0.03, -0.16, 1.0, 1.0, 0.85, (1.37, 0.71, 1.6, 0.5)), 'wf_splash': (0.06, -1.08, 1.0, 1.0, 0.94, (1.6, 0.8, 1.5, 0.5)),
         'wf_mist': (0.008, 0.045, 1.0, 1.0, 0.65, (1.3, 0.8, 1.4, 0.35)), 'wf_spray': (0.0, 0.11, 1.0, 1.0, 0.51, (1.5, 0.7, 1.3, 0.35))}


def hotaru_sprite():
    """A hot centre inside a softer citron penumbra. Additive RGB on black."""
    from PIL import Image
    y, x = np.mgrid[-63:64:2, -63:64:2] / 64.
    r2 = x*x + y*y
    g = (1.6*np.exp(-r2*150) + .47*np.exp(-r2*24) + .15*np.exp(-r2*4)) * np.maximum(0, 1-r2)
    rgb = np.stack([g, g, g*.68], axis=-1)
    data = io.BytesIO()
    Image.fromarray(np.uint8(255*np.clip(rgb, 0, 1))).save(data, 'TGA')
    return data.getvalue()



FIREFLY_SHADER = """rt_waterfall/firefly
{
	nopicmip
	nomipmaps
	{
		map rt_waterfall/hotaru.tga
		blendFunc GL_ONE GL_ONE
		rgbGen entity
	}
}
"""


def add_flow(scene_dir, src=None):
    """maps/<map>.xw3b (version 2) with the falling water's flow records, added to the scene build's pack. With src (the
    generator's --out folder) holding fallcol.npz (v4): FLOW4's records and the aerated layers' vertex colours in the
    stream (matched to the scene's vertices by position), and src's maps/<map>.xdrf (the toro nagashi's drifts) packed"""
    scene_dir = Path(scene_dir)
    mats = json.loads((scene_dir / 'materials.json').read_text(encoding='utf-8'))
    info = json.loads((scene_dir / 'scene.json').read_text(encoding='utf-8'))
    fc = Path(src) / 'fallcol.npz' if src else None
    v4 = bool(fc and fc.exists())
    table = FLOW4 if v4 else FLOW
    recs, aer_mats = [], set()
    for m in sorted(mats, key=lambda m: m['index']):
        vals = [0.0] * 24
        f = table.get(m['name'])
        if f:
            vals[1:6] = f[:5]
            if v4 and f[5]:
                vals[6] = 1.0
                vals[7:11] = f[5]
                aer_mats.add(m['index'])
            vals[23] = 3.0
        recs.append(struct.pack('<24f', *vals) + b'\0' * (18 * 64))
    nv = int(info['vertices'])
    pk3 = scene_dir / info['pk3']
    stream = np.zeros((nv, 3), '<u4')
    matched = 0
    if v4:
        from scipy.spatial import cKDTree
        with zipfile.ZipFile(pk3) as z:
            xs = z.read('maps/%s.xscn' % info['map'])
        cnt = struct.unpack_from('<10I', xs, 8)
        off = struct.unpack_from('<10I', xs, 48)
        V = np.frombuffer(xs, '<f4', cnt[0] * 7, off[0]).reshape(-1, 7)[:, :3]
        I = np.frombuffer(xs, '<u4', cnt[1], off[1])
        meshes = np.frombuffer(xs, '<u4', cnt[2] * 8, off[2]).reshape(-1, 8)
        lods = np.frombuffer(xs, '<u4', cnt[3] * 4, off[3]).reshape(-1, 4)
        parts = np.frombuffer(xs, '<i4', cnt[4] * 4, off[4]).reshape(-1, 4)
        inst = np.frombuffer(xs, '<f4', cnt[6] * 16, off[6]).reshape(-1, 16)
        d = np.load(fc)
        tree = cKDTree(d['pos'])
        for ins in inst:
            W = ins[:12].reshape(3, 4)
            mi = int(np.frombuffer(ins[12:13].tobytes(), '<u4')[0])
            fl_, nl_ = int(meshes[mi][4]), int(meshes[mi][5])
            if not nl_:
                continue
            lo = lods[fl_]
            for pi in range(int(lo[0]), int(lo[0] + lo[1])):
                fi, ni, vo, mat = parts[pi]
                if int(mat) not in aer_mats:
                    continue
                vid = np.unique(I[fi:fi + ni]).astype(np.int64) + int(vo)
                wp = V[vid] @ W[:, :3].T + W[:, 3]
                dist, k = tree.query(wp)
                ok = dist < 0.05
                col = d['col'][k[ok]].astype(np.uint32)
                stream[vid[ok], 2] = col[:, 0] | (col[:, 1] << 8) | (col[:, 2] << 16) | (col[:, 3] << 24)
                matched += int(ok.sum())
    blob = struct.pack('<4s3I', b'XW3B', 2, len(recs), nv) + stream.tobytes() + b''.join(recs)
    with zipfile.ZipFile(pk3, 'a', zipfile.ZIP_DEFLATED) as z:
        names = z.namelist()
        if 'maps/%s.xw3b' % info['map'] not in names:
            z.writestr('maps/%s.xw3b' % info['map'], blob)
        impacts = Path(src) / 'impacts.json' if src else None
        if impacts and impacts.exists() and 'maps/%s.xfx' % info['map'] not in names:
            pack_spray(z, info['map'], json.loads(impacts.read_text(encoding='ascii')))
        xd = Path(src) / (info['map'] + '.xdrf') if src else None
        if xd and xd.exists() and 'maps/%s.xdrf' % info['map'] not in names:
            z.writestr('maps/%s.xdrf' % info['map'], xd.read_bytes())
        if src:
            furin.pack(z, Path(src), info['map'])
        if 'shaders/rt_waterfall.shader' not in names:  # the fireflies' glow (the .xenv's r_rtTestFireflyShader)
            z.writestr('shaders/rt_waterfall.shader', FIREFLY_SHADER)
            z.writestr('rt_waterfall/hotaru.tga', hotaru_sprite())
    soft = sorted(m['index'] for m in mats if m['name'] in SOFT_CARDS)
    with zipfile.ZipFile(pk3) as z:
        env = z.read('maps/%s.xenv' % info['map']).decode('ascii') if 'maps/%s.xenv' % info['map'] in z.namelist() else ''
    line = [l.split()[1:] for l in env.splitlines() if l.startswith('r_sceneBlendCoarseMaterials')]
    if line and sorted(map(int, line[0])) != soft:
        # the generator wrote glTF material indices; the scene's own order (materials.json) is the one the renderer
        # reads: the line rewritten in the pack (a zip member cannot be replaced in place: the pack is copied)
        print('r_sceneBlendCoarseMaterials %s -> soft layer indices %s' % (' '.join(line[0]), soft))
        env = ''.join(('r_sceneBlendCoarseMaterials %s\n' % ' '.join(map(str, soft))) if l.startswith('r_sceneBlendCoarseMaterials')
                      else l + '\n' for l in env.splitlines())
        tmp = Path(str(pk3) + '.tmp')
        with zipfile.ZipFile(pk3) as zi, zipfile.ZipFile(tmp, 'w', zipfile.ZIP_DEFLATED) as zo:
            for it in zi.infolist():
                data = env.encode('ascii') if it.filename == 'maps/%s.xenv' % info['map'] else zi.read(it.filename)
                zo.writestr(it, data, compress_type=it.compress_type)
        os.replace(tmp, pk3)
    print('flow: %d of %d materials (%d aerated, %d vertices coloured), %d vertices -> %s' % (
        sum(1 for m in mats if m['name'] in table), len(recs), len(aer_mats), matched, nv, pk3))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out')
    ap.add_argument('--flow', help='a gltf2scene.py build folder: add the flow records to its pack')
    ap.add_argument('--src', help='with --flow: the generator\'s --out folder (v4: fallcol.npz, the .xdrf)')
    a = ap.parse_args()
    if a.flow:
        add_flow(a.flow, a.src)
    elif a.out:
        build(Path(a.out))
    else:
        ap.error('--out or --flow')


if __name__ == '__main__':
    main()
