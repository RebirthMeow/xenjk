"""Weathered bridge joinery and lantern finishes for the moonlit garden.

Long grain follows the U axis of rt_waterfall_art.sweep. Each board's main
faces take V 0..0.8 and its four exposed bevels read the narrow wear strip.
The bronze and stone repeat in both directions on turned and swept parts.
"""
import numpy as np
from PIL import Image, ImageDraw
from scipy.ndimage import zoom

import rt_waterfall_art as A


def _noise(shape, seed, ny, nx, octaves=1, gain=.52):
    """Periodic, centred noise with independent scales along and across the timber."""
    rng = np.random.default_rng(seed)
    h, w = shape
    layer = np.zeros(shape, np.float32)
    for i in range(octaves):
        sy, sx = min(ny << i, h), min(nx << i, w)
        field = rng.standard_normal((sy, sx), dtype=np.float32)
        order = 3 if max(sy, sx) < 96 else 1
        layer += gain**i * zoom(field, (h/sy, w/sx), order=order, mode='grid-wrap', grid_mode=True)
    return np.clip(layer, -3, 3)


def _uv(shape):
    h, w = shape
    return ((np.arange(w, dtype=np.float32)[None, :]+.5)/w,
            (np.arange(h, dtype=np.float32)[:, None]+.5)/h)


def _abrasion(shape, seed, count, length, slope):
    """Groups of hairline scratches left by one dragging object."""
    rng = np.random.default_rng(seed)
    h, w = shape
    img = Image.new('L', (w, h))
    draw = ImageDraw.Draw(img)
    for _ in range(count):
        x, y = rng.random(2)*(w, h)
        angle = rng.normal()*slope
        for j in range(rng.integers(1, 5)):
            y += rng.uniform(1, 5)
            start = rng.uniform(-.25, .25)*length
            end = start + rng.uniform(.1, 1.)*length
            col = int(rng.uniform(60, 250))
            for dx in (-w, 0, w):
                for dy in (-h, 0, h):
                    draw.line((x+start+dx, y+start*angle+dy, x+end+dx, y+end*angle+dy), fill=col)
    return np.asarray(img, np.float32)/255


def _finish(colour, height, strength, rough, metal=None):
    # Compact the generated cache. Normal and ORM PNG conversion happens in Mats.
    return A.TexSet(np.clip(np.rint(colour), 0, 255).astype(np.uint8),
                    np.clip(height, 0, 1).astype(np.float32), strength,
                    np.clip(rough, .13, .96).astype(np.float32),
                    None if metal is None else np.clip(metal, 0, 1).astype(np.float32))


def lacquer():
    """Hand-brushed cinnabar over black lacquer, worn down to cedar at the corners."""
    shape = (512, 2048)
    _, v = _uv(shape)
    edge = A.sstep(.798, .84, v)*A.sstep(1, .98, v)
    grain = _noise(shape, 31, 36, 6, 4)
    brush = _noise(shape, 32, 160, 13, 2)
    cloud = _noise(shape, 33, 3, 13, 6)
    pits = _noise(shape, 34, 130, 450, 3)
    slides = _abrasion(shape, 35, 104, 82, .45)
    rain = A.sstep(.45, 1.85, _noise(shape, 36, 4, 92, 4))
    # Bleached lip, dark undercoat and a smaller area of bare fibres.
    damage = _noise(shape, 37, 12, 121, 5, .75) + .29*brush + .23*pits
    damage += 1.72*edge + .4*rain + .36*cloud + .9*slides
    faded = A.sstep(2., 3.5, damage)
    flake = A.sstep(3.56, 3.95, damage)
    bare = A.sstep(4.15, 4.68, damage)
    coat = A.lerp(A.C(137, 23, 14), A.C(211, 54, 22), A.sstep(-2.3, 2.3, cloud+.23*grain))
    coat *= (1+.014*grain+.012*brush-.115*rain)[..., None]
    coat = A.lerp(coat, A.C(233, 112, 50), .26*faded+.26*slides)
    coat = A.lerp(coat, A.C(47, 20, 14), flake)
    timber = A.C(157, 96, 53)*(1+.15*grain+.09*brush)[..., None]
    colour = A.lerp(coat, timber, bare)
    height = .65+.012*grain+.007*brush-.08*faded-.18*flake-.05*slides
    height += (.005+.026*bare)*pits
    rough = .296+.057*cloud+.021*grain-.098*rain+.18*slides+.104*faded+.24*bare
    return _finish(colour, height, 3.1, rough)


_BOARDS = 4


def deck_uv(geom, k):
    """Put the board in a different portion of the atlas, alternating grain direction."""
    p, n, uv, tri = geom
    uv = uv.copy()
    if k % 3 == 1:
        uv[:, 0] *= -1
    uv[:, 1] = ((k % _BOARDS) + uv[:, 1])/_BOARDS
    return p, n, uv, tri


def _cedar(board):
    shape = (256, 2048)
    u, v = _uv(shape)
    seed = 160 + 30*board
    # Keep the first and last texels of each board subdued, so the atlas
    # reads as dark joints even after filtering and mipmap generation.
    edge = A.sstep(.78, .86, v) + A.sstep(.04, .0, v)
    warp = _noise(shape, seed, 3, 8, 4, .35)
    curve = .075*np.sin(np.pi*2*(u+.19*board)) + .039*warp
    fibre = _noise(shape, seed+1, 125, 18, 2)
    cut = _noise(shape, seed+2, 52, 7, 3)
    # A flat cut through concentric rings gives the swept cathedrals. Knot
    # sockets deflect both the growth bands and the split checks round them.
    centre = (.24, .82, -.095, .45)[board]
    y = v-centre + curve
    rings = (17+board*2)*np.sqrt(y*y + (.14+.034*warp)**2)
    knot = np.zeros(shape, np.float32)
    for x0, y0 in (((.38, .42),), (), ((.2, .27), (.83, .64)), ((.58, .57),))[board]:
        dist = np.hypot((u-x0)*8, v-y0)
        rings += 2.08*np.exp(-41*dist**2)
        knot = np.maximum(knot, A.sstep(.074, .033, dist+.006*cut))
    phase = rings+.11*cut+.027*fibre
    late = A.sstep(.42, .97, np.cos(2*np.pi*phase))
    split = A.sstep(.95, .999, np.cos(2*np.pi*(phase+.15)))
    split *= A.sstep(.5, 2., _noise(shape, seed+3, 13, 8, 3))
    scuff = _abrasion(shape, seed+4, 46, 76, .84)
    weather = _noise(shape, seed+5, 3, 18, 6)
    wet = A.sstep(.12, 1.52, weather+.18*cut+.64*edge)
    base = A.lerp(A.C(155, 109, 73), A.C(152, 145, 132), A.sstep(-1.5, 2., weather+.24*cut))
    luminance = (1., .91, 1.05, .95)[board]*(1+.061*cut+.039*fibre-.15*late+.095*scuff)
    luminance *= (1-.48*knot)*(1-.6*split)*(1-.32*edge)*(1-.22*wet)
    height = .57+.045*cut+.024*fibre+.083*late-.11*knot-.21*split-.12*edge-.052*scuff
    rough = .62+.047*cut-.34*wet-.039*late+.13*split+.1*scuff
    return base*luminance[..., None], height, rough


def planks():
    """Four damp cedar boards with individual grain and wear."""
    colour, height, rough = (np.concatenate(parts) for parts in zip(*map(_cedar, range(_BOARDS))))
    return _finish(colour, height, 3.3, rough)


def brass():
    """Turned gold bronze. Exposed ridges stay bright while recesses gather verdigris."""
    shape = (1024, 1024)
    _, v = _uv(shape)
    field = _noise(shape, 41, 7, 7, 6)
    pitting = _noise(shape, 42, 139, 124, 3)
    casting = _noise(shape, 43, 48, 50, 4)
    tooling = _noise(shape, 44, 360, 2, 2)
    scuff = _abrasion(shape, 45, 156, 61, .66)
    # Narrow bands around the neck and lower collar of a giboshi.
    lip = np.exp(-((v-.77)/.032)**2)+np.exp(-((v-.895)/.019)**2)
    oxide = field+.45*casting+.22*pitting+1.25*lip-.36*scuff
    tarnish = A.sstep(-1.25, 1.12, oxide)
    patina = A.sstep(1.32, 1.92, oxide)
    bronze = A.lerp(A.C(244, 197, 108), A.C(141, 90, 43), tarnish)
    salts = A.lerp(A.C(43, 71, 61), A.C(105, 157, 127), A.sstep(.5, 2.6, casting+.4*pitting))
    colour = A.lerp(bronze, salts, patina)
    colour *= (1+.028*tooling+.03*pitting+.09*scuff)[..., None]
    rough = .185+.175*tarnish+.35*patina+.036*tooling+.074*scuff
    height = .41+.009*tooling+.017*casting+.008*pitting-.051*scuff+patina*(.105+.048*pitting)
    return _finish(colour, height, 2.1, rough, 1-.97*patina)


def lantern_stone():
    """Granite with broken mineral grains, runoff stains and lichen colonies."""
    shape = (1024, 1024)
    cloud = _noise(shape, 51, 5, 5, 6)
    grit = _noise(shape, 52, 212, 178, 3)
    pores = _noise(shape, 53, 489, 489, 2)
    rain = A.sstep(.58, 2., _noise(shape, 54, 3, 29, 5)+.23*grit)
    mica = A.sstep(.72, 1.61, grit+.31*pores)
    quartz = A.sstep(-.68, -1.68, grit+.42*pores)
    granite = A.lerp(A.C(137, 135, 129), A.C(43, 42, 38), mica)
    granite = A.lerp(granite, A.C(216, 210, 196), quartz)
    granite *= (1+.087*cloud+.065*pores-.31*rain)[..., None]
    # Powdery discs with scalloped yellow rims, then deeper moss in damp pockets.
    cells, _, _ = A.tex_worley(shape, 28, 55)
    mottling = _noise(shape, 56, 24, 24, 4)
    dist = cells+.067*mottling+.05*grit+.017*pores
    colony = A.sstep(.41, .28, dist)*A.sstep(.62, 1.45, cloud+.4*mottling)
    lichen = A.lerp(A.C(130, 138, 101), A.C(203, 190, 118), A.sstep(.19, .35, dist))
    moss = A.sstep(.98, 1.87, _noise(shape, 57, 4, 7, 6)+.33*mottling+.65*rain)
    turf = A.lerp(A.C(45, 54, 26), A.C(109, 126, 48), A.sstep(-1.5, 2, grit+mottling))
    colour = A.lerp(A.lerp(granite, lichen, colony), turf, moss)
    rough = .69+.063*cloud-.21*rain-.13*quartz+.17*moss+.08*colony
    height = .42+.051*cloud+.036*grit+.022*pores-.067*mica+.12*colony+.19*moss
    return _finish(colour, height, 3.2, rough)
