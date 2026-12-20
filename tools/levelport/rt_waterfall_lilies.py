"""Water lilies for the garden, in Quake coordinates. All parts are solid or two-sided meshes."""

import math

import numpy as np

import rt_waterfall_art as A


def _wax():
    """Young jade and mature olive leaves share one atlas, each with its own freckles and rain beads."""
    fields = []
    for i in range(2):
        size = 512
        v, u = (np.mgrid[:size, :size] + .5) / size
        x, y = (u - .5) / .46, (.5 - v) / .46
        r = np.hypot(x, y)
        seed = 681 + 13*i
        rng = np.random.default_rng(seed)
        n = A.tex_fbm(r.shape, 7, seed)
        grain = A.tex_fbm(r.shape, 96, seed+1, 3)
        # Primary ribs fan out from the petiole. Secondary branches alternate
        # along each rib before dissolving into the finest capillaries.
        ray = np.arctan2(y, x) * 15/math.tau + .21*(n-.5)
        arc = (ray + .5) % 1 - .5
        lateral = np.abs(arc) * r
        main = np.exp(-(lateral / (.012+.019*(1-r)))**2)
        branch = (r*17 - lateral*4 + .26*np.sign(arc) + .32*n) % 1 - .5
        ribs = (main + .4*np.exp(-(branch/.07)**2)*(1-np.abs(arc))) * A.sstep(0, .12, r)
        cells, other, _ = A.tex_worley(r.shape, 56, seed+2)
        fibre = np.exp(-((other-cells)*17)**2)
        veins = ribs + .16*fibre
        value = .17 + .56*n + .23*grain - .17*r + .27*veins
        value += .27*np.exp(-r*r*40) + .13*A.sstep(.89, 1, r)
        young = [(17, 55, 45), (60, 125, 86), (174, 202, 106)]
        mature = [(23, 45, 32), (80, 107, 54), (188, 180, 76)]
        col = A.ramp(value, mature if i else young)
        spots, _, _ = A.tex_worley(r.shape, 21, seed+3)
        rust = A.sstep(.07, .015, spots) + A.sstep(.65, .78, n + .18*r + .07*grain)
        col = A.lerp(col, A.C(122, 53, 24), np.minimum(1, rust)*(.68 if i else .24))
        height = .35 + .15*n + .13*veins + .033*grain
        rough = .27 + .14*grain + .08*rust
        for j in range(34):
            px, py = rng.uniform(.05, .95, 2)
            radius = rng.uniform(.003, .022)**1.12
            d = ((u-px)**2+(v-py)**2) / radius**2
            bead = np.sqrt(np.maximum(0, 1-d))
            height += 12*radius*bead
            rough[d < 1] = .065
            col *= (1-.3*bead)[..., None]
            col += 84*np.exp(-(((u-px)/radius+.36)**2+((v-py)/radius+.4)**2)*12)[..., None]
        fields.append((col, height, rough))
    color, h, roughness = [np.concatenate(a, axis=1) for a in zip(*fields)]
    return A.TexSet(color, h, 3.1, roughness)


def _silk():
    """Radially stretched satin filaments on pink and cream tepals."""
    v, u = (np.mgrid[:256, :512]+.5) / 256
    cross = np.abs(2*(u % 1)-1)
    fibre = A.tex_fbm(v.shape, (3, 106), 408, 4)
    variation = A.tex_fbm(v.shape, (4, 14), 410)
    color = A.ramp(.68*v + .24*cross + .12*variation,
                   [(255, 245, 236), (255, 166, 177), (195, 45, 91), (115, 23, 61)])
    color[u>1] = A.ramp(.78*v+.21*cross, [(246, 248, 251), (255, 230, 181),
                                         (249, 163, 103), (187, 81, 47)])[u>1]
    color *= (.86 + .2*fibre + .09*variation)[..., None]
    return A.TexSet(color, .23*fibre + .16*variation, 1.7, .38+.15*fibre)


def _pad(center, radius, heading, tile, rng):
    # Open V-shaped sinus at the stem. A rippled outside ring lifts through
    # the water meniscus. Small scallops break up the otherwise regular edge.
    notch = rng.uniform(.09, .33)
    a = np.linspace(notch, math.tau-notch, 33)
    s = np.sin(a)
    phase = rng.uniform(0, math.tau)
    rim = 1 + .043*np.cos(3*a+phase) + .016*np.sin(8*a-phase)
    if rng.random() < .39:
        j = rng.integers(3, len(a)-3)
        rim[j-1:j+2] *= [.97, .86, .95]
    r = np.array([.24, .72, .94, 1])[:, None]
    x = r*rim*np.cos(a)
    y = r*rim*s*(.93+.035*np.cos(a))
    z = radius * (.018*r + .025*r**3 + r**7*(.026*np.sin(5*a+phase) + .012*np.cos(11*a)))
    z += .27*r*(x*math.cos(phase) + y*math.sin(phase))
    c, s = math.cos(heading), math.sin(heading)
    p, uv, tri = A.grid_mesh(radius*(x*c-y*s), radius*(x*s+y*c), z, (tile+.5+.46*x)*.5, .5-.46*y)
    p = np.vstack((p, [0,0,0])) + center
    uv = np.vstack((uv, [(tile+.5)*.5, .5]))
    k = np.arange(len(a)-1)
    tri = np.vstack((tri[:, ::-1], np.c_[k*0+len(p)-1,k,k+1]))
    return A.mesh(p, A.smooth_normals(p,tri), uv, tri)


def _petal(root, yaw, width, reach, height, tile):
    # A folded cross-section, a rounded base, and a taper ending in a curved tip.
    u, t = np.meshgrid([-1.,0.,1.], [0., .24, .58, .84, 1.])
    w = np.array([.18,.67,1.,.61,.028])[:, None]
    y = u*w*width
    x = .28 + reach*t**1.35 - width*w*u*u*.24
    z = height*t + width*w*u*u*.26 + .18*t*u
    c, s = math.cos(yaw), math.sin(yaw)
    p, uv, tri = A.grid_mesh(x*c-y*s, x*s+y*c, z, (tile+.5+.43*u)*.5, .94-.88*t)
    tri = tri[:, ::-1]
    return A.mesh(p+root, A.smooth_normals(p, tri), uv, tri)


def _bloom(center, size, tile, bud, rng, mats, add):
    pads, silk, pollen = mats
    root = center + [0,0,size*(.83 if bud else .29)]
    base = center + [0,0,-3]
    add(pads, A.tube([base,root], [.26,.22], seg=6), 'lilies')
    # Outer petals unfurl almost horizontally, leaving a tight, upright inner cup.
    layers = [(7,.19,.22,1.04), (5,.13,.13,1.11)] if bud else [
        (11,.201,1,.27), (9,.221,.82,.55), (7,.186,.6,.71), (6,.14,.4,.67)]
    for n,width,reach,height in layers:
        offset = rng.uniform(0,math.tau)
        for j in range(n):
            angle = offset + j*math.tau/n + rng.uniform(-.09,.09)
            add(silk, _petal(root, angle, width*size, reach*size*rng.uniform(.91,1.1),
                             height*size*rng.uniform(.84,1.15), tile), 'lilies')
    if not bud:
        add(pollen, A.lathe(root, [(.01,0),(.21*size,.28*size),(.13*size,.38*size),(.01,.41*size)], seg=10), 'lilies')
        for j in range(15):
            a = math.tau*j/15
            out = np.array([math.cos(a), math.sin(a), 0])
            tip = root + size*(out*.245+[0,0,rng.uniform(.39,.52)])
            add(pollen, A.tube([root+out*.1*size, tip, tip+[0,0,.22]], [.065,.122,.046], seg=4), 'lilies')


def build_lilies(add, M, wz, pond_d, in_reflection_zone, obstacles=(), *, moor=None):
    """Plant blooms and pads, returning occupied (x, y, radius) disks.

    With moor, send each plant's world-space meshes together so it pivots
    at the waterline. Otherwise batch the static geometry through add.
    """
    wax = M.pbr('wf_lily_wax', 'lily_wax1024', _wax, double_sided=True)
    silk = M.pbr('wf_lily_silk', 'lily_silk512', _silk, double_sided=True)
    gold = M.L.material('wf_pollen', rgb=(.99,.46,.038), rough=.45)
    for material, tint in ((wax,[.016,.028,.018]), (silk,[.17,.105,.12]), (gold,[.21,.11,.018])):
        M.L.w.doc['materials'][material]['emissiveFactor'] = tint
    rng = np.random.default_rng(228)
    avoid = list(obstacles) + [(-150,-235,29),(-135,-165,28),(45,15,35),(300,-110,38)]
    occupied = []

    def bloom(x, y, size, tile, bud, radius):
        parts = {}

        def collect(material, geometry, group):
            parts.setdefault(material, []).append(geometry)

        anchor = (x, y, wz)
        _bloom(np.array(anchor), size, tile, bud, rng, (wax, silk, gold),
               collect if moor is not None else add)
        if moor is not None:
            moor(anchor, [(mat, A.merge(*meshes)) for mat, meshes in parts.items()], radius)

    def clear(x,y,r):
        if in_reflection_zone(x,y) or abs(y-120)<58+r or pond_d(x,y)>-23-r:
            return False
        if y>210 and abs(x)<187+r:
            return False
        return all(math.hypot(x-a,y-b)>r+s+1 for a,b,s in avoid+occupied)

    # Offset the planting to keep the waterfall's central reflection open.
    # Each tuple gives the center, bloom radius, tepal atlas tile and pad count.
    groups = [(-201,-158,6.6,1,5), (-78,-198,7.8,0,7), (24,-188,6.4,1,5),
              (67,-157,5.2,0,5), (172,-145,7.1,0,6), (231,-86,6.5,1,5),
              (188,-36,5.4,0,4), (105,-17,7.6,0,5), (89,31,5.1,1,4),
              (239,24,7.4,0,6), (-278,-6,5.6,0,4), (-217,247,7.2,1,6),
              (245,256,6.2,0,5)]
    for i,(cx,cy,size,tile,count) in enumerate(groups):
        if not clear(cx,cy,size):
            continue
        bloom(cx, cy, size, tile, False, size)
        occupied.append((cx,cy,size))
        phase = rng.uniform(0,math.tau)
        for j in range(count+1):
            bud = j == count and i%3 == 1
            if j == count and not bud:
                continue
            radius = 3 if bud else rng.uniform(6.3,12.7)
            for k in range(12):
                theta = phase+j*2.4+k*.81
                d = radius+size+rng.uniform(1,8)+k*1.6
                x,y = cx+d*math.cos(theta), cy+d*math.sin(theta)
                if clear(x,y,radius):
                    if bud:
                        bloom(x, y, size*.74, tile, True, radius)
                    else:
                        p = np.array([x,y,wz+.19])
                        pad = _pad(p, radius, theta+math.pi+rng.uniform(-1,1), rng.integers(2), rng)
                        if moor is None:
                            add(wax, pad, 'lilies')
                        else:
                            moor((x, y, wz), [(wax, pad)], radius)
                    occupied.append((x,y,radius))
                    break
    return occupied
