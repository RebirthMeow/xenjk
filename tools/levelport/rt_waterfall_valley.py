"""Moonrise over the garden. Geometry and materials in Quake coordinates."""
import math

import numpy as np
from PIL import Image, ImageDraw

import rt_waterfall_art as A
from rt_waterfall_pagoda import build_pagoda
from rt_waterfall_maple import make_maple
from rt_showcase import box_geom


def _moon():
    """Paint basalt plains, brighter highlands, crater rims and ejecta."""
    y, x = np.mgrid[-256:256, -256:256] / 256
    n = A.tex_fbm(x.shape, 6, 244, 7)
    fine = A.tex_fbm(x.shape, 55, 245, 4)
    mare = np.zeros_like(x)
    for u, v, r in ((-.5, -.1, .4), (-.22, -.47, .34), (.24, -.24, .21),
                    (.39, .01, .24), (.72, -.22, .13), (-.31, .16, .16)):
        mare = np.maximum(mare, 1 - np.hypot(x-u, y-v)/r)
    value = 155 + n*68 + fine*36 - 62*A.sstep(-.15, .24, mare + (n-.6)*1.6)
    rng = np.random.default_rng(788)
    for u, v, r in rng.uniform([-1, -1, .012], [1, 1, .075], (65, 3)):
        d = np.hypot(x-u, y-v)/r
        value += 23*np.exp(-((d-1)*6)**2) - 13*np.exp(-d*d)
    return value[..., None] * A.C(1, .96, .81)


def _cedar():
    """A fine, irregular skyline even when a cedar is only 40 pixels high."""
    im = Image.new('RGBA', (256, 512), (19, 38, 42, 0))
    draw = ImageDraw.Draw(im)
    rng = np.random.default_rng(702)
    draw.polygon([(128, 0), (136, 511), (123, 511)], fill=(56, 49, 42))
    for i in range(160):
        t = rng.random()
        y = 8 + t*424
        w = (1 if i % 2 else -1) * (6 + 108*t**.68) * rng.uniform(.44, 1)
        col = tuple(int(k*rng.uniform(.76, 1.25)) for k in (29, 51, 49))
        c = rng.uniform(.18, .88)
        for j in range(20):
            s = j/20
            u, v = 128 + w*s, y + abs(w)*(s*c-.27*s*s)
            h = rng.uniform(.25, 1)*(8+17*t)*(1-.65*s)
            draw.polygon([(u-6, v+3), (u, v-h), (u+w*.1, v-1), (u+4, v+5)], fill=col)
    return np.asarray(im)


def skyline(add, M, top_z, ground_z):
    # The disk has its own mesh so it also appears in reflections. Leave the
    # engine's global moon texture alone. A narrow opening in the NE ridge
    # frames the moon from the path.
    moon = M.emissive('wf_moon', 'harvest512', _moon, (1, .98, .94), 1.65)
    az, el = np.radians([65, 22.4])
    direction = np.array([np.cos(az)*np.cos(el), np.sin(az)*np.cos(el), np.sin(el)])
    east = np.array([np.sin(az), -np.cos(az), 0])
    up = np.cross(east, direction)
    theta = np.arange(96)*np.pi/48
    xy = np.c_[np.cos(theta), np.sin(theta)]
    xy = np.vstack([[0, 0], xy])
    centre = np.array([-124, -615, 54]) + 6200*direction
    k = np.arange(96)
    add(moon, A.mesh(centre + 320 * xy @ np.array([east, up]), np.tile(-direction, (97, 1)),
                     .5 + xy * [.49, -.49], np.c_[k*0, k+1, (k+1)%96+1]), 'moon')

    # Overlapping ridgelines with a blue cast at distance. Angular noise is
    # sampled on a circle so both sides of the seam meet at the same point.
    rng = np.random.default_rng(88)
    cedar = M.pbr('wf_sugi', 'sugi512', _cedar, alpha='MASK', double_sided=True)
    for tier, radius in enumerate([1570, 2420, 3820]):
        a = np.linspace(0, 2*np.pi, 1537)
        x, y = np.cos(a), np.sin(a)
        def noise(freq, seed):
            return A.fbm_pts(np.c_[x, y]*freq, seed+tier, 5)
        dip = np.exp(-((x-.4)**2 + (y-.9)**2)*9)
        h = (.12 + .08*tier + .46*(noise(3, 831)-.31)
             + .16*(noise(17, 317)-.5) + .08*(noise(98, 98)-.5) - .165*dip)
        r = radius * (.93 + .16*noise(7, 998))
        z = np.maximum(h*radius, 230)
        mat = M.L.material('wf_hills%d' % tier, rgb=(.022, .044, .06))
        # The far ridges pick up a little scattered skylight, independent of
        # which way their faces point.
        M.L.w.doc['materials'][mat]['emissiveFactor'] = [tier*.11, tier*.17, tier*.23]
        p, uv, tri = A.grid_mesh(np.array([r*x, r*x]), np.array([r*y, r*y]),
                                 np.array([z*0-150, z]), np.array([x, x]), np.array([y, y]))
        add(mat, (p, A.smooth_normals(p, tri), uv, tri), 'ridge')
        if tier == 0:
            for i in range(0, len(a)-1, 4):
                height = rng.uniform(70, 220)
                add(cedar, A.card((x[i]*r[i], y[i]*r[i], z[i]+.25*height),
                                  np.array([-y[i], x[i], 0])*.22*height, (0, 0, height*.5)), 'ridge%d' % (i//192))

    # Staggered groves, with windows left for the temple and the water.
    for cx, cy, count, size in [(-855, 780, 38, 348), (-575, 930, 12, 205),
                                (789, 840, 35, 335), (1050, 100, 48, 525),
                                (-1030, -190, 40, 410), (-760, -950, 57, 490),
                                (550, -1030, 59, 450), (918, -524, 33, 430)]:
        xx, yy = rng.normal((cx, cy), (170, 128), (count, 2)).T
        zz = (top_z if cy > 500 else ground_z)(xx, yy)
        for x, y, z in zip(xx, yy, zz):
            if cy > 500 and (y < 535 or abs(x) < 115 or -450 < x < -125):
                continue
            if cy < 500 and (y > 325 or (abs(x) < 680 and y > -770)):
                continue
            h = size*rng.uniform(.55, 1.24)
            # Keep the lunar disc clear from both the path and chase camera.
            if y > 500 and abs(x+124-.466*(y+615)) < .135*(y+615):
                h = min(h, .297*(y+615)-z)
                if h < 50:
                    continue
            for th in rng.uniform(0, math.pi) + np.arange(2)*math.pi/2:
                add(cedar, A.card((x, y, z+.46*h), np.array([np.cos(th), np.sin(th), 0])*.19*h,
                                  (0, 0, h*.5)), 'forest%d' % cx)

    build_pagoda(add, M, -260, 957, float(top_z(-260, 957)), .92, -.34)
    M.L.light('temple', (-257, 832, 442), (1, .34, .08), 95, 6, shadow=False)


def _silk():
    v, u = np.mgrid[:256, :256]/256
    rib = np.abs(np.sin(v*np.pi*18))**.25
    bright = np.exp(-8*(v-.55)**2)
    color = A.lerp(A.C(161, 26, 6), A.C(255, 200, 99), bright)
    # A five-petal plum blossom printed on either face, with a fine double border.
    x, y = (u*2 % 1-.5)*1.16, v-.5
    d = np.hypot(x, y)
    a = np.arctan2(y, x)
    mark = ((d < .122 + .034*np.sin(a*5)) & (d > .032)) | (abs(d-.18) < .009) | (abs(d-.20) < .004)
    color[mark] *= [.69, .31, .17]
    return color * (.62+.30*rib+.08*A.tex_fbm(v.shape, 24, 6))[..., None]


def bridge_lamps(add, M, arc_z, y0, y1):
    L = M.L
    iron, gold = L.mat['wf_iron'], L.mat['wf_brass']
    silk = M.emissive('wf_chochin', 'ume256', _silk, (1, .59, .32), 2.2)
    for side, edge in [(-1, y0), (1, y1)]:
        for i, x in enumerate([-297, -152, 152, 297] if side < 0 else [-225, 225]):
            z = float(arc_z(x))
            y = edge + side*21
            add(iron, A.member((x, edge, z+42), (x, y, z+42), (1, 0, 0), 4, 4), 'lamp')
            c = (x, y, z+58)
            add(silk, A.lathe(c, [(6,-12), (9,-9), (10,-4), (10,4), (9,9), (6,12)], seg=20), 'lamp')
            for s in (-1, 1):
                add(iron, A.lathe(c, [(6, 12*s-1.6), (6, 12*s+1.6)], seg=16), 'lamp')
                add(gold, A.lathe(c, [(6.2, 13*s-.55), (6.2, 13*s+.55)], seg=16), 'lamp')
            add(gold, A.lathe(c, [(6,13.5), (2,14.3), (1,17), (.1,17.5)], seg=16), 'lamp')
            L.light('silk%d_%d' % (side, i), (x, y + side*9, z+50), (1, .33, .072), 86, 4.8, shadow=False)


def maples(add, M, ground_z, top_z):
    for i, (x, y, scale, yaw) in enumerate([
            (-462, -155, 1.21, -.55), (405, -174, 1.14, 3.55),
            (-333, 305, .88, .2), (355, 302, 1.18, 2.92),
            (-508, -523, 1.51, .15), (328, -492, 1.26, 2.9),
            (575, 57, 1.39, .43), (-735, 215, 1.55, -.78),
            (402, -747, 1.45, 3.1), (-166, -970, 1.56, -.15),
            (-531, 558, .63, 3.45), (575, 624, .84, 3.15)]):
        z = float((top_z if y > 510 else ground_z)(x, y))
        make_maple(add, M.pbr, x, y, z, scale, yaw, 601+i,
                   ground_z=ground_z if y < 400 else None)
        if y < 400:
            base = np.array([x,y,z])
            lean = np.array([17*math.cos(yaw), 17*math.sin(yaw), 32])
            M.L.collide('maple_base%d' % i, box_geom(base+np.array([-10,-10,-5])*scale,
                                                      base+np.array([10,10,24])*scale))
            M.L.collide('maple_trunk%d' % i, box_geom(base+(lean-[8,8,12])*scale,
                                                       base+(lean+[8,8,46])*scale))
        # A pool of warm light through the lower canopy, like the lanterns
        # lining the path. Keep the lights local to avoid washing the pond.
        if i < 6:
            M.L.light('maple%d' % i, (x+45*math.cos(yaw), y+45*math.sin(yaw), z+42),
                      (1, .32, .08), 71*scale, 5*scale, shadow=False)


def _susuki():
    """Autumn silver grass. Brush the seed heads along individual bent stems."""
    im = Image.new('RGBA', (512, 512), (103, 94, 50, 0))
    draw = ImageDraw.Draw(im)
    rng = np.random.default_rng(99)
    for i in range(87):
        plume = i < 11
        x = rng.uniform(153, 360)
        bend = rng.uniform(-142, 145)
        h = rng.uniform(330, 427) if plume else rng.uniform(90, 313)
        w = 1.6 if plume else rng.uniform(2, 6)
        t = np.linspace(0, 1, 12)
        stem = np.c_[x+bend*t*t, 512-h*t + (0 if plume else 87)*t**4]
        col = np.array([154, 146, 74] if i%4 else [199, 130, 41])*rng.uniform(.52, 1.15)
        for j in range(11):
            s = w*(1-.86*t[j]**3)
            a, b = stem[j:j+2]
            draw.polygon([tuple(a-[s,0]), tuple(a+[s,0]), tuple(b+[s,0]), tuple(b-[s,0])],
                         fill=tuple((col*(.36+.68*t[j])).astype(int)))
        if plume:
            for f in np.linspace(0, 1, 70):
                xx, yy = stem[-1]+[.35*bend*f, -84*f+28*f*f]
                q = rng.normal()*6*(1-f**3)
                draw.line((xx, yy, xx+q, yy-13+abs(q)), (250, rng.integers(181, 231), 144), 2)
    return np.asarray(im)


def path_garden(add, M, ground_z, pond_d, path, leaf):
    """Plant the approach in uneven drifts and leave the path's sightline open."""
    rng = np.random.default_rng(325)
    reeds = M.pbr('wf_susuki', 'susuki512', _susuki, alpha='MASK', double_sided=True)
    M.L.w.doc['materials'][reeds]['emissiveFactor'] = [.033, .023, .012]
    for k, (cx, cy, r) in enumerate([
            (-276,-406,65), (-396,-296,91), (-55,-415,69), (85,-289,74),
            (331,-301,115), (-360,-622,99), (158,-570,136), (-325,-854,172),
            (670,-230,154), (-700,-89,141), (-762,-533,128), (483,-681,183),
            (-554,283,103), (566,294,79), (885,97,126), (50,-949,186)]):
        # Small mossy outcrops are the anchors for the taller grasses.
        for j in range(5):
            x, y = rng.normal((cx, cy), r*.39)
            if min(math.hypot(x-a, y-b) for a,b in path) < 65:
                continue
            w = rng.uniform(.12,.36)*r
            body, cap = A.rock((x,y,float(ground_z(x,y))-3), (w,.8*w,.64*w), 6150+k*5+j, -8, sub=2)
            add(M.L.mat['wf_rock'], body, 'outcrops')
            add(M.L.mat['wf_moss'], cap, 'outcrops')
        for a, b in rng.normal((cx, cy), .62*r, (9, 2)):
            xx, yy = rng.normal((a, b), 13, (7, 2)).T
            zz = ground_z(xx, yy)
            for x,y,z in zip(xx, yy, zz):
                if min(math.hypot(x-i, y-j) for i,j in path) < 37 or z < -6:
                    continue
                h = rng.uniform(18, 49)*(.65 if -240 < x < 25 else 1)
                for yaw in rng.uniform(0, math.pi)+np.arange(2)*math.pi/2:
                    add(reeds, A.card((x,y,z+h*.44), np.array([math.cos(yaw), math.sin(yaw), 0])*h*.47,
                                      (0,0,h*.5)), 'meadow%d' % k)

    # Gather windfall along the path edges and beneath the nearest trees.
    for k, (cx,cy) in enumerate([(-395,-218), (316,-262), (-460,-490), (-245,-520), (-201,-347),
                                (245,-478), (-133,-890), (-318,271), (355,258), (-105,-592), (26,-292)]):
        x, y = rng.normal((cx,cy), (90, 65), (195, 2)).T
        for px,py,pz,d in zip(x, y, ground_z(x,y), pond_d(x,y)):
            if d < 7:
                continue
            yaw, r = rng.uniform(0, math.tau), rng.uniform(2.1, 4.7)
            a, b = r*math.cos(yaw), r*math.sin(yaw)
            add(leaf, A.card((px,py,pz+rng.uniform(.32,.86)), (a,b,.18), (-b,a,.21)), 'windfall%d' % k)
