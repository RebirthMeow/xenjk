"""A three-storey pagoda for the far ridge. Quake coordinates, Z up."""

import math

import numpy as np

import rt_waterfall_art as A
from rt_showcase import box_geom


def _tiles():
    """Glazed grey kawara. Round cover tiles run down the pitch over stepped pans."""
    v, u = np.mgrid[:256, :256] / 256
    rib = np.sqrt(np.maximum(0, 1 - (5 * ((8 * u + .5) % 1 - .5)) ** 2))
    pan = (6 * v) % 1
    grit = A.tex_fbm(v.shape, 16, 207)
    height = .6 * rib + .22 * pan + .07 * grit
    value = .75 + .24 * rib + .1 * grit + .28 * pan - .2 * (pan < .05)
    return A.TexSet(A.C(75, 86, 101) * value[..., None], height, 3, .4 - .12 * rib + .1 * grit)


def _windows():
    """Three bays of screens, each lit from a different point behind the paper."""
    v, u = np.mgrid[:128, :512] / np.array([128, 512])[:, None, None]
    bay = np.floor(3 * u).astype(int)
    local = (3 * u) % 1
    offset = np.take([.73, .46, .15], bay)
    light = np.take([.80, 1, .68], bay) * np.exp(-1.5 * ((local - offset)**2 + (v - .65)**2))
    paper = A.tex_fbm(v.shape, (8, 32), 888)
    col = A.lerp(A.C(119, 45, 12), A.C(255, 210, 122), light)
    col *= (.91 + .11 * paper)[..., None]
    lattice = (np.abs((6 * local) % 1 - .5) > .45) | (np.abs((5 * v) % 1 - .5) > .45)
    col[lattice] *= .19
    col[(np.abs(local - .5) < .025) | (np.abs(local - .5) > .43)] *= .08
    return col


def build_pagoda(add, M, x, y, z, scale=1.0, yaw=0.0):
    """Place the foundation at (x,y,z). Yaw is in radians. Scenery beyond the play area."""
    mats = M.L.mat
    red, gold, stone, wood = (mats['wf_' + name] for name in ('lacquer', 'brass', 'granite', 'deck'))
    roof = M.pbr('wf_kawara', 'kawara256', _tiles)
    glow = M.emissive('wf_shoji', 'shoji512', _windows, (1, .68, .38), .72)
    # A narrow strip of the light filtering between rafters at the edge of each roof.
    slit = M.L.material('wf_eave_light', emissive=(1, .31, .055), strength=.13)
    centre, side = {}, {}

    def put(mat, geom, group=side):
        group.setdefault(mat, []).append(geom)

    def platform(mat, radius, bottom, top):
        put(mat, box_geom((-radius, -radius, bottom), (radius, radius, top)), centre)

    def beam(mat, u, r, h, width, depth, height):
        c = np.array([u, -r, h])
        half = .5 * np.array([width, depth, height])
        put(mat, box_geom(c - half, c + half, 1/48))

    def eaves(radius, height, top, inner):
        # Four roof faces meet on the hips. A concave pitch and a separate,
        # steeply accelerating kick along the fascia keep the corners light.
        u, t = np.meshgrid(np.linspace(-1, 1, 17), np.linspace(0, 1, 7))
        r = radius + (inner - radius) * t
        X, Y = r * u, -r
        Z = height + (top - height) * (.28 * t + .72 * t**2) + .17 * radius * u**6 * (1-t)**2

        def sheet(mat, xg, yg, zg, ug, vg):
            points, uv, tri = A.grid_mesh(xg, yg, zg, ug, vg)
            put(mat, (points, A.smooth_normals(points, tri), uv, tri))

        sheet(roof, X, Y, Z, X/48, r/48)
        sheet(wood, X[::-1], Y[::-1], Z[::-1]-10, X[::-1]/64, r[::-1]/48)
        for mat, low, high in ((red, -10, -6), (slit, -6, -4.6), (roof, -4.6, 0)):
            xx, yy = np.repeat(X[:1], 2, 0), np.repeat(Y[:1], 2, 0)
            zz = Z[0] + np.array([[low], [high]])
            sheet(mat, xx, yy, zz, xx/48, np.broadcast_to([[.75], [.05]], xx.shape))

        hip = np.c_[X[:, -1], Y[:, -1], Z[:, -1] + 1]
        tip = hip[0] + (5, -5, 7)
        put(roof, A.tube(np.vstack([tip, hip]), [1, 4, 4, 4, 4, 4, 4, 4], seg=7))
        # A bronze bell and long diamond-shaped wind catcher hang clear of the corner.
        put(gold, A.lathe(hip[0] + (-3, 3, 0),
                          [(.3, -44), (2.8, -36), (.65, -29), (.65, -25), (4.6, -25),
                           (3, -22), (2.5, -17), (1, -16), (1, -8)], seg=7))

    platform(stone, 112, -40, 7)
    platform(stone, 104, 7, 16)
    platform(stone, 107, 16, 20)
    for floor, height, radius, top, inner in ((24, 95, 130, 126, 45),
                                              (127, 192, 116, 223, 39),
                                              (224, 284, 103, 352, 5)):
        wall, rail = radius * .52, radius * .71
        platform(wood, rail + 6, floor - 8, floor)
        platform(red, wall, floor, height + 4)
        platform(wood, inner + 1, height, top)
        eaves(radius, height, top, inner)

        # A recessed lantern-like core with a gallery encircling it. Each facade
        # owns only its right corner column, bracket, and balustrade post.
        put(glow, A.card((0, -wall-1, (floor+height-12)/2),
                         (wall-2, 0, 0), (0, 0, (height-floor-29)/2)))
        for level, dep, tall in ((floor + 8, 6, 4), (height - 20, 7, 5), (height - 10, 12, 4)):
            beam(red, 0, wall, level, 2 * wall + 12, dep, tall)
        for u in (-wall/3, wall/3, wall):
            beam(red, u, wall, (floor+height-18)/2, 7, 8, height-floor-18)
            beam(gold, u, wall, height-24, 8, 9, 3)
            # Interlocking bracket arms project out from each column towards the eave.
            for j in range(3):
                beam(red, u, wall+6+j*7, height-18+j*4, 5, 16+j*6, 4)
                beam(wood, u, wall+14+j*10, height-16+j*4, 13+j*4, 5, 4)
        for level, thick in ((5, 2), (13, 2.5), (20, 3.5)):
            beam(red, 0, rail, floor+level, 2*rail + (12 if level == 20 else 0), thick, thick)
        for u in np.linspace(-rail, rail, 9)[1:]:
            main = abs(abs(u) - rail) < .1 or abs(u) < .1
            beam(red, u, rail, floor+10, 4 if main else 2, 4 if main else 2, 26 if main else 19)
            if main:
                beam(gold, u, rail, floor+24, 5, 5, 3)

    # The spire carries nine graduated discs, a flame and a jewel.
    platform(roof, 12, 344, 355)
    profile = [(13, 0), (17, 4), (9, 8), (12, 13), (6, 20), (4, 22)]
    for i in range(9):
        h, r = 26 + 8*i, 18 - i
        profile.extend([(4, h), (r, h+1), (r, h+3), (4, h+5)])
    profile.extend([(3, 103), (7, 111), (2, 126), (6, 130), (4, 136), (.2, 148)])
    put(gold, A.lathe((0, 0, 352), profile, seg=12), centre)

    def place(mat, geom, angle):
        c, s = math.cos(angle), math.sin(angle)
        R = np.array([[c, s, 0], [-s, c, 0], [0, 0, 1]])
        P, N, uv, T = geom
        add(mat, ((P @ R)*scale + (x, y, z), N @ R, uv, T), 'pagoda')

    for mat, parts in centre.items():
        place(mat, A.merge(*parts), yaw)
    for mat, parts in side.items():
        face = A.merge(*parts)
        for i in range(4):
            place(mat, face, yaw + i*math.pi/2)
