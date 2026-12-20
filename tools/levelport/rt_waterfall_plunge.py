"""Local currents and breaking whitewater for the waterfall garden.

All three parts of an impact use the same footprint: a stationary flow map,
a fringe with actual height, and droplets in rt_waterfall_spray. Units match
the game. X is east, Y north. UV zero is the southwest corner of the pond.
"""
import math

import numpy as np
from scipy.ndimage import map_coordinates

import rt_waterfall_art as A
from rt_waterfall_current import circulate


def footprints(foot_y, wz, shelves):
    # x, y, surface height, half-width of the falling curtain, relative force
    pool = [(0, foot_y-10, wz, 85, 1.)]
    ledges = []
    for x, y, z in shelves:
        pool.append((x-math.copysign(3, x), y-102, wz, 19, .69 if x < 0 else .56))
        ledges.append((math.copysign(114, x), y-29, z, 13, .34))
    return pool, ledges


def flow_field(bounds, impacts, size=768):
    """Encode XY velocity, distance of travel and trapped air (RGBA).

    Bake the falls as line sources. Deflect flow round the two partially
    submerged boulders. Decay velocity more slowly than entrained air so
    moving highlights extend into the clear water beyond the whitewater.
    """
    x0, x1, y0, y1 = bounds
    u = (np.arange(size)+.5)/size
    x, y = np.meshgrid(x0+u*(x1-x0), y0+u*(y1-y0))
    shape = x.shape
    eddy = A.tex_fbm(shape, 21, 941, 4)-.5
    curl = A.tex_fbm(shape, 12, 953, 4)-.5
    vx, vy, mass, travel, air = np.zeros((5, *shape))
    for cx, cy, _, w, force in impacts:
        # Soften the shoulders of the curtain. The side streams spread
        # radially and the middle flows straight through the plunge pool.
        dx, dy = x-cx, y-cy
        along = dx - .90*w*np.tanh(dx/(.79*w))
        down = dy + 4.5*np.sin(dx*.12) + 2.5*np.sin(dx*.31)
        radius = np.hypot(along, down)
        distance = np.maximum(0., radius + 7*eddy + 10*curl)
        span = 182*force**.86
        weight = A.sstep(span, 0, distance) * (.77+.23*force)
        # The wakes have a preferred downstream direction even right
        # beneath the sheet, where the radial gradient alone is undefined.
        ax = along + radius*(.43*curl+.28*eddy)
        ay = down - 7
        speed = np.maximum(1., np.hypot(ax, ay))
        vx += weight * ax/speed
        vy += weight * ay/speed
        travel += weight**3 * distance
        mass += weight**3
        streaks = .56*curl + .38*eddy + .11*np.sin(dx*.23+distance*.07+curl*4)
        plume = np.exp(-distance/(42*force))
        air = np.maximum(air, np.maximum(0, 1.36*plume + streaks) * A.sstep(.82*span, .32*span, distance))
    travel /= np.maximum(1e-6, mass)
    for cx, cy, r in [(-28, impacts[0][1]-40, 14), (46, impacts[0][1]-26, 11)]:
        dx, dy = x-cx, y-cy
        d = np.maximum(1, np.hypot(dx, dy))
        band = np.exp(-((d-r)/8)**2)
        projection = (dx*vx + dy*vy) / (d*d)
        vx -= band*dx*projection
        vy -= band*dy*projection
        # Two eddies shed from the downstream flanks.
        for sign in (-1, 1):
            xx, yy = dx-sign*r*.8, dy+r*1.32
            wake = np.exp(-(xx**2 + yy**2)/(r*r*1.38))
            vx += sign*.64*wake*yy/r
            vy -= sign*.64*wake*xx/r
            air += wake*(.07+.18*eddy)
        air += .37*band
        travel += 5*band
    if len(impacts) == 3:
        circulate(x, y, vx, vy)
    # Neutral texels on all borders, including the mip footprint.
    border = np.minimum.reduce([x-x0, x1-x, y-y0, y1-y])
    fade = A.sstep(2, 17, border)
    scale = fade / np.maximum(1, np.hypot(vx, vy))
    rgba = np.dstack([.5+.5*vx*scale, .5+.5*vy*scale, travel/(6*37.5), air*fade])
    return np.uint8(np.clip(rgba*255+.5, 0, 255))


def bubbles(size=512):
    """Seamless channels for the two moving samples in waterImpact()."""
    shape = (size, size)
    turbulence = A.tex_fbm(shape, 5, 804, 6)
    flecks = A.tex_fbm(shape, 21, 807, 4)
    # Twist the cell walls into filaments, then break them into smaller patches.
    yy, xx = np.mgrid[:size,:size]

    def bend(seed):
        return size*(.089*(A.tex_fbm(shape, 6, seed, 5)-.5) +
                     .014*(A.tex_fbm(shape, 37, seed+11, 3)-.5))

    coords = [yy+bend(90), xx+bend(91)]
    a, b, _ = A.tex_worley(shape, (20, 32), 819)
    c, d, _ = A.tex_worley(shape, (68, 79), 820)
    lace = np.maximum(A.sstep(.2, .015, b-a), .76*A.sstep(.14, .025, d-c))
    lace = map_coordinates(lace, coords, order=1, mode='grid-wrap')
    micro = .46*flecks + .36*A.sstep(.66, .08, c) + .18*lace
    lace *= A.sstep(.19, .76, .65*flecks+.35*turbulence)
    return np.uint8(255*np.dstack([micro, turbulence, lace, np.ones(shape)]))


def whitewater(size=512):
    # No vertical gradient in the scrolling texture. The moving cells
    # pass through a stationary opacity envelope on the mesh.
    micro, turbulence, lace, _ = bubbles(size).astype(float).transpose(2, 0, 1)/255
    white = .25*lace + .45*micro + .3*turbulence
    alpha = np.clip(2.1*(turbulence-.49) + 1.1*lace + .51*micro, 0, 1)
    return np.dstack([149+105*white, 194+60*white, 217+37*white, alpha*255])


def crests(L, mat, colors, sources):
    """Fan overlapping, torn lobes forward along the base of each sheet."""
    rng = np.random.default_rng(591)
    parts = []
    for cx, cy, z, half, energy in sources:
        count = max(4, round(half/7))
        for i in range(count):
            x = cx + half*((i+.5)*2/count-1)
            y = cy + rng.uniform(-3, 2)
            width = half/count*rng.uniform(1.45, 2.1)
            height = (4.1+8*energy)*rng.uniform(.67, 1.25)
            yaw = rng.uniform(-.4, .4)
            phi = rng.uniform(0, math.tau)
            u, t = np.meshgrid(np.linspace(-1, 1, 21), np.linspace(0, 1, 10))
            edge = 1-u*u
            fold = .11*np.sin(9*u+phi+2*t)+.08*np.sin(16*u-phi-3*t)
            # A short arc gets pulled back toward the surface by gravity.
            X = x + width*u*(1+.38*t) + yaw*t*height
            Y = y - energy*(2+22*t+8*edge) - 3*fold
            loft = (4*t*(1-t))*(.5+.5*edge+fold)
            Z = z - 1.6 + height*loft
            p, uv, tr = A.grid_mesh(X, Y, Z, .63*u+phi, t*.88+phi)
            n = A.smooth_normals(p, tr)
            # Upstream face points toward the fall. Bias normals upward
            # for diffuse light scattered through the aerated volume.
            n[:, 2] = np.abs(n[:, 2])+.3
            alpha = A.sstep(0., .63, edge)*A.sstep(1., .52, t)*(.85+.15*np.cos(u*9+phi))
            alpha *= A.sstep(1.21, .62, loft)
            parts.append(A.mesh(p, n, uv, tr))
            colors.append((p, np.c_[np.full(len(p), 255), np.zeros((len(p), 2)), 255*alpha.ravel()]))
        # A second, narrow roll follows the actual seam behind the higher
        # lobes. Its torn top thins to nothing against the falling sheet.
        u, t = np.meshgrid(np.linspace(-1, 1, int(half*1.45)+1), np.linspace(0, 1, 7))
        x = cx+half*1.14*u
        peak = (np.sin(.64*x+1.7) + np.cos(1.22*x-1.6) + np.cos(.24*x-1.1)) / 3
        y = cy - (4+9*t+2.7*peak)*(.64+.36*energy)
        h = z - 1.1 + (6+6*energy)*(1+.58*peak)*t
        p, uv, tr = A.grid_mesh(x, y, h, x/24., t*.66 + .12*peak)
        n = np.tile((0., -.64, .77), (len(p), 1))
        alpha = A.sstep(1., .74, np.abs(u))*A.sstep(.97, .23, t)
        parts.append(A.mesh(p, n, uv, tr))
        colors.append((p, np.c_[np.full(len(p), 255), np.zeros((len(p), 2)), 252*alpha.ravel()]))
    L.render('fall_splash', A.merge(*parts), mat)
