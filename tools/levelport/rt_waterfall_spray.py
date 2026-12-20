"""Airborne water for Hotaru. All simulation runs in scene_fx.vert.

Source coordinates and velocities are in game units (37.5 per metre), times
in seconds. The falls face -Y. The mist lifts off the water, while two
populations of droplets fall back under gravity.
"""

import math
import random
import struct


def _smooth(x):
    t = min(1., max(0., x))
    return t * t * (3 - 2 * t)


def _textures():
    """Grayscale drives the shader's light/dark tint, alpha gives coverage.
    Use top-origin, uncompressed BGRA TGA. The renderer builds the mipmaps.
    """
    rng = random.Random(811)
    field = [rng.uniform(-1., 1.) for _ in range(256 * 256)]

    def noise(x, y):
        i, j = math.floor(x), math.floor(y)
        u, v = _smooth(x - i), _smooth(y - j)
        a, b = (j & 255) * 256, ((j + 1) & 255) * 256
        s, t = i & 255, (i + 1) & 255
        return ((1 - v) * (field[a+s] * (1-u) + field[a+t] * u)
                + v * (field[b+s] * (1-u) + field[b+t] * u))

    def cloud(x, y):
        # Fold the coarse billows over finer wisps. Rotation and expansion
        # of overlapping puffs keep the silhouette moving.
        u = x + .24 * noise(2*x, 2*y)
        v = y + .24 * noise(2*x+45, 2*y)
        f = sum(.59**i * noise(u * (3 << i), v * (3 << i)) for i in range(5))
        edge = _smooth((.98 - math.hypot(x, y)) * 1.7)
        return .68 + .27*f, edge * _smooth(.61 + .43*f)

    def pearl(x, y):
        r = math.hypot(x, y)
        shine = math.exp(-22 * ((x+.2)**2 + (y+.24)**2))
        return .65 + .34*shine + .24*r, _smooth((.87-r)*2.2) * (.78 + .3*shine)

    def texture(n, sample):
        data = bytearray(struct.pack('<BBB9xHHBB', 0, 0, 2, n, n, 32, 40))
        for j in range(n):
            for i in range(n):
                val, alpha = sample((2*i+1)/n-1, (2*j+1)/n-1)
                c = round(255 * min(1., max(0., val)))
                data.extend((c, c, c, round(255 * min(1., max(0., alpha)))))
        return data

    # A dispersing cluster of finer spindrift, with a broken outer fringe.
    # Its low-frequency alpha survives even when the beads become subpixel.
    n = 128
    scatter = texture(n, lambda x, y: (.81, .36 * cloud(x, y)[1]))
    for _ in range(400):
        x, y = rng.gauss(64, 20), rng.gauss(64, 21)
        if math.hypot(x-64, y-64) > 58:
            continue
        r = .6 + rng.random()**3 * 2.3
        for j in range(int(y-r), int(y+r)+1):
            for i in range(int(x-r), int(x+r)+1):
                coverage = _smooth(1 - math.hypot(i-x, j-y)/r)
                k = 18 + 4*(j*n+i) + 3
                scatter[k] = max(scatter[k], round(255 * coverage))
    return [('veil', texture(128, cloud)), ('spindrift', scatter), ('bead', texture(32, pearl))]


def _emitter(tex, width, rate, life, size, growth, alpha, fade, position, velocity,
             dark, light, soft, gravity=0., spin=0., drag=0., wander=False):
    # XFX v1 emitter, 128 words. Offsets follow scene_fx.vert E() and
    # cp77fx.EMITTER. Use the shader's position range for the spawn volume.
    flags = (1024 if gravity else 0) | (8192 if wander else 0)
    if tex == 2:
        flags |= 1  # only tiny specular glints add light
    raw = bytearray(512)
    struct.pack_into('<3If', raw, 0, tex, flags, math.ceil(rate*life[1]), 2.37)

    def put(word, *values):
        struct.pack_into('<%df' % len(values), raw, word*4, *values)

    put(4, *(rate*f for f in (.87, 1, .72, .91, .76, .67, .96, .87)), *life)
    put(14, *size, *growth)
    put(26, *alpha, *fade)
    put(36, 0., 1., -spin, spin, *([1.]*8))
    put(55, -width, *position[:2], width, *position[2:])
    put(61, *velocity, *([1.]*8), 0., 0., -gravity, *([drag]*8))
    put(93, *dark, *light, 1., soft)
    if wander:
        put(112, 7., 6., 5., .014, .55, .49, .64, .1, 1., .75)
    return bytes(raw)


def _plume(width, energy):
    # Scale the footprint separately from the height. A smaller jet's
    # launch speed and flight time fall together, preserving gravity.
    s = math.sqrt(energy)
    density = (.11 + .89*width/85) * s
    yield _emitter(
        0, width, 17*density, (1.9, 3.25),
        (43*s, 88*s, 29*s, 55*s), (.38, .56, .71, .81, .88, .93, .97, 1.),
        (.26, .53), (0., .68, 1., .88, .6, .35, .12, 0.),
        (-31*s, 5*s, -11*s, 14*s), (-10*s, -26*s, 4*s, 13*s, -9*s, 16*s),
        (.55, .75, .91), (1.46, 1.49, 1.54), 1.5, spin=.073, drag=.32, wander=True)
    yield _emitter(
        1, width, 172*density*(1. if width > 40 else 1.72), (.49*s, .72*s),
        (10*s, 23*s, 13*s, 28*s), (.29, .5, .65, .78, .86, .92, .97, 1.),
        (.87, 1.4), (0., 1., 1., .94, .78, .52, .22, 0.),
        (-18*s, 3*s, -4*s, 9*s), (-39*s, -81*s, 49*s, 39*s, -17*s, 122*s),
        (.65, .91, 1.09), (2.33, 2.31, 2.25), .44, gravity=367.875, spin=.25, drag=.66)
    yield _emitter(
        2, width, 693*density, (.83*s, .99*s),
        (.28*s, .99*s, .41*s, 1.24*s), (.5, 1., 1., 1., .98, .92, .8, .61),
        (.48, 1.15), (0., 1., .97, .92, .81, .66, .42, 0.),
        (-25*s, 3*s, -6*s, 9*s), (-54*s, -86*s, 56*s, 54*s, -14*s, 168*s),
        (.53, .75, .93), (1.75, 1.78, 1.72), .095, gravity=367.875)


def pack_spray(z, mapname, sources):
    """Add an XFX and three shared sprites to an open scene ZipFile.
    Each source is (x, y, surface_z, half_width, energy).
    """
    textures, emitters, systems, places = [], [], [], []
    for name, image in _textures():
        path = 'textures/%s/%s.tga' % (mapname, name)
        if len(path) >= 64:
            raise ValueError('XFX texture path too long: ' + path)
        z.writestr(path, bytes(image))
        textures.append(struct.pack('<64s4I', path.encode('ascii'), 1, 1, 0x80000000, 0))
    for i, (x, y, height, width, energy) in enumerate(sources):
        first = len(emitters)
        emitters.extend(_plume(width, energy))
        systems.append(struct.pack('<2I2f', first, len(emitters)-first, 3200., 0.))
        places.append(struct.pack('<12fIffI', 1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, height,
                                  i, 1., 0., ((i+1)*2654435761) & 0xffffffff))
    # Each record is a multiple of 16 bytes, including the padded header.
    sections = (textures, emitters, systems, places)
    offsets, body = [], bytearray()
    for rows in sections:
        offsets.append(48 + len(body))
        body.extend(b''.join(rows))
    header = struct.pack('<4sI4I4I8x', b'XFX\0', 1, *map(len, sections), *offsets)
    z.writestr('maps/%s.xfx' % mapname, header + body)
