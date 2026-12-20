"""Garden maples. A windswept trunk and scaffold support fans of arching twigs."""
import math

import numpy as np
from PIL import Image, ImageDraw
from scipy.ndimage import distance_transform_edt

import rt_waterfall_art as art


def _leaf(draw, x, y, size, angle, squash, colour):
    """Paint the folded halves of seven individually toothed lobes."""
    c, s = math.cos(angle) * size, math.sin(angle) * size

    def pos(u, v):
        return x + u * c * squash + v * s, y + u * s * squash - v * c

    def tint(light):
        return tuple(min(255, int(k * light)) for k in colour)

    for k in range(-3, 4):
        a, r = k * .61, (1, .92, .76, .47)[abs(k)]
        dx, dy = math.sin(a) * r, math.cos(a) * r

        def point(t, w):
            return pos(t * dx + w * dy, t * dy - w * dx)

        for sign in (-1, 1):
            side = [pos(0, 0), point(.18, sign * .091)]
            for j in range(6):
                t = .27 + .107 * j
                w = .175 * math.sin(math.pi * (t + .05)) ** .75
                side.extend([point(t + .045, sign * (w + .035)), point(t, sign * w * .83)])
            side.append(point(1, 0))
            draw.polygon(side, fill=tint(.92 + sign * .09 + k * .014))
            draw.polygon([point(.47, 0), point(.67, sign * .125), side[-1]], fill=tint(1.08 + sign * .08))
        draw.line((pos(0, 0), point(.8, 0)), fill=tint(.72), width=1)


def fallen():
    """Serrated, folded leaves on the path and on the pond."""
    im = Image.new('RGBA', (256, 256), (151, 45, 18, 0))
    draw = ImageDraw.Draw(im)
    draw.line((128, 157, 139, 244), (158, 59, 18), 4)
    _leaf(draw, 128, 157, 127, 0, 1, (235, 71, 15))
    return np.asarray(im)


def _sprays():
    """Four cutouts in one atlas. Stems start at the middle of the bottom edge."""
    rng = np.random.default_rng(441)
    n = 512
    atlas = np.empty((2 * n, 2 * n, 4), dtype=np.uint8)
    for i, (red, gold) in enumerate((((128, 16, 36), (225, 40, 23)),
                                     ((169, 17, 29), (255, 89, 24)),
                                     ((182, 22, 22), (255, 132, 30)),
                                     ((211, 47, 18), (255, 180, 42)))):
        # Render oversize for fine teeth. Greedy mip filtering otherwise
        # gives the cutout a black rim, so dilate colour under clear texels.
        w = n * 2
        img = Image.new('RGBA', (w, w))
        draw = ImageDraw.Draw(img)
        leaves = []
        for k in range(7):
            x = w * .5
            y = w * (.996 - abs(k - 3) * .074)
            end = np.array([.5 + (k - 3) * .119, .095 + .045 * (k - 3) ** 2])
            end += rng.uniform(-.04, .04, 2)
            if k != 3:
                draw.line((w * .5, w * .996, x, y), (83, 31, 19), 5)
            for j in range(1, 7):
                f = j / 6
                px, py = (1 - f) * np.array([.5, .996 - abs(k - 3) * .074]) + f * end
                px = w * (px + rng.uniform(-.019, .019))
                py *= w
                draw.line((x, y, px, py), (97, 36, 23), 7 - j)
                x, y = px, py
                for side in (-1, 1):
                    a = (k - 3) * .32 + side * rng.uniform(.46, 1.55)
                    lx, ly = x + w * .055 * math.sin(a), y - w * .055 * math.cos(a)
                    sz = w * rng.uniform(.078, .123)
                    if not sz * .85 < lx < w - sz * .85 or not sz < ly < w - sz:
                        continue
                    draw.line((x, y, lx, ly), (152, 46, 18), 3)
                    warmth = np.clip(rng.uniform(-.25, .52) + .55 * f, 0, 1)
                    rgb = (1 - warmth) * np.array(red) + warmth * np.array(gold)
                    leaves.append((lx, ly, sz, a, rng.uniform(.56, 1), rgb))
        rng.shuffle(leaves)
        for j, (*geom, rgb) in enumerate(leaves):
            _leaf(draw, *geom, rgb * (.69 + .47 * j / len(leaves)))
        arr = np.asarray(img.resize((n, n), Image.Resampling.LANCZOS)).copy()
        nearest = distance_transform_edt(arr[..., 3] < 100, return_distances=False, return_indices=True)
        arr[..., :3] = arr[tuple(nearest)][..., :3]
        row, col = divmod(i, 2)
        atlas[row*n:(row+1)*n, col*n:(col+1)*n] = arr
    return atlas


def _fan(origin, angle, pitch, length, tile, roll):
    """A paired, drooping spray bent across its middle. Local Y follows the stem."""
    c, s = math.cos(angle), math.sin(angle)
    along = np.array([c, s, 0])
    across = np.array([s, -c, roll]) * .49
    points, uv = [], []
    for v, a in ((0, pitch + .38), (.5, pitch), (1, pitch - .38)):
        centre = origin + length * (along * (v * math.cos(a)) + [0, 0, v * math.sin(a)])
        for u in (0, 1):
            points.append(centre + length * across * (2 * u - 1))
            uv.append(((tile % 2 + .004 + .992 * u) / 2, (tile // 2 + .996 - .992 * v) / 2))
    tris = np.array([[0, 1, 2], [2, 1, 3], [2, 3, 4], [4, 3, 5]])
    points = np.array(points)
    normals = art.smooth_normals(points, tris)
    normals[:, 2] += .27
    return art.mesh(points, normals, uv, tris)


def _buttress(base, d, rng, ground):
    """Fluted buttress with a fork. Bury the open ends of both tubes."""
    side = np.array([-d[1], d[0], 0]) / np.linalg.norm(d)
    sign = rng.choice([-1, 1])
    reach = rng.uniform(1.03, 1.33)
    bend = sign*rng.uniform(2.8, 6.2)
    f = np.array([.23, .41, .58, .78, .94, 1.06])
    path = (reach*f[:, None]*d + bend*np.array([0,.58,.87,.28,-.24,-.32])[:, None]*side)
    path[:, 2] = ground(path) + [8, 3.4, 1.5, .4, -1, -5]
    fork = path[2] + np.array([.08, .23, .37])[:, None]*d
    fork += sign*np.array([3, 8, 15])[:, None]*side
    fork[:, 2] = ground(fork) + [1.25, -.15, -4]
    return art.merge(art.tube(np.vstack([base, path]), [7, 6.5, 5, 3.8, 2.7, 1.8, .6], 10),
                     art.tube(np.vstack([path[2], fork]), [2.7, 2.35, 1.6, .55], 7))


def make_maple(add, pbr, x, y, z, scale=1., yaw=0., seed=0, ground_z=None):
    """A 230-unit maple swept towards +X before yaw (radians). Uses the garden's Mats.pbr."""
    level = pbr.__self__.L
    bark = level.mat['wf_bark']
    leaf = level.mat.get('wf_momiji')
    if leaf is None:
        leaf = pbr('wf_momiji', 'momiji_1024_v1', _sprays, alpha='MASK', double_sided=True)
        # Cheap transmission in the shadows, modulated by the cutout's albedo.
        level.w.doc['materials'][leaf]['emissiveFactor'] = [.036, .028, .015]

    rng = np.random.default_rng(seed)
    c, s = math.cos(yaw), math.sin(yaw)
    rotation = np.array([[c, s, 0], [-s, c, 0], [0, 0, 1]])
    root_rng = np.random.default_rng(seed+10000)

    def ground(points):
        world = (points @ rotation)*scale + [x, y, z]
        return (ground_z(world[:, 0], world[:, 1])-z)/scale

    wood, sprays = [], []
    spine = np.array([(0, 0, -9), (0, 0, 4), (5, -3, 18), (20, -6, 36), (23, -4, 52),
                      (19, 4, 65), (23, 10, 79), (42, 11, 103), (47, 4, 119), (45, -4, 136),
                      (54, -9, 158), (67, -6, 175), (69, 0, 190)], float)
    spine[2:, :2] += np.cumsum(rng.normal(0, 1.7, (len(spine)-2, 2)), axis=0)
    wood.append(art.tube(spine, [20, 16, 12, 11, 10, 9.4, 8.2, 7, 6, 5.4, 4, 3, 2], 12))
    for i in range(8):
        a = i * math.pi / 4 + rng.uniform(-.2, .2)
        d = np.array([math.cos(a), math.sin(a), 0]) * rng.uniform(30, 52)
        if ground_z is not None:
            wood.append(_buttress(spine[2], d, root_rng, ground))
        else:
            wood.append(art.tube([spine[2], d * .32 + [0, 0, 5], d * .68, d - [0, 0, 9]], [7, 6, 4, 1], 6))

    # The long low arm extends over water. Shorter higher arms turn back
    # across the specimen, leaving spaces for sky between levels.
    arms = [(4, (66, -19, 87), (141, -36, 96)),
            (5, (8, 46, 90), (-36, 85, 107)),
            (6, (-16, -7, 123), (-58, -32, 130)),
            (7, (87, 42, 127), (120, 71, 136)),
            (7, (42, -40, 139), (24, -81, 138)),
            (8, (26, 42, 151), (10, 76, 169)),
            (9, (92, -29, 163), (119, -44, 167)),
            (10, (21, -7, 178), (-19, 10, 183)),
            (11, (76, 22, 193), (90, 39, 200)),
            (12, (60, -13, 203), (51, -30, 208))]
    warmth = rng.uniform(-.65, .55)
    for index, control, tip in arms:
        start = spine[index]
        tip = tip + rng.normal(0, [8, 9, 4])
        middle = control + rng.normal(0, [5, 5, 4])
        arm = np.array([start, (start + middle) / 2 + rng.normal(0, 4, 3), middle,
                        (middle + tip) / 2 + rng.normal(0, 4, 3), tip])
        radius = 6.8 - .43 * (index - 4)
        wood.append(art.tube(arm, radius * np.array([1, .88, .65, .43, .24]), seg=7))
        bearing = math.atan2(tip[1] - start[1], tip[0] - start[0])
        for j in range(7):
            a = bearing + (j - 3) * .61 + rng.uniform(-.16, .16)
            base = arm[4 - (abs(j - 3) + 1) // 2]
            vec = np.array([math.cos(a), math.sin(a), 0]) * rng.uniform(25, 47)
            bud = base + vec + [0, 0, rng.uniform(1, 14)]
            wood.append(art.tube([base, base + .38 * vec + [0, 0, 9],
                                  bud - .31 * vec + rng.normal(0, 3, 3), bud],
                                 [1.8, 1.35, .85, .4], seg=5))
            tone = warmth + rng.normal(.85, .48) + (bud[2] - 128) / 95
            for k in range(10):
                # Inner shoots rise to meet the moon. Longer ones hang down
                # through the lower edge, breaking up the silhouette.
                pitch = rng.uniform(-.63, .65)
                tile = int(np.clip(round(tone + pitch + rng.normal(0, .55)), 0, 3))
                sprays.append(_fan(bud, a + k * 2.4 + rng.uniform(-.35, .35),
                                   pitch, rng.uniform(20, 37), tile, rng.uniform(-.68, .68)))

    for group, material, label in ((wood, bark, 'trunks'), (sprays, leaf, 'momiji')):
        p, n, uv, t = art.merge(*group)
        add(material, ((p @ rotation) * scale + [x, y, z], n @ rotation, uv, t), '%s_%d' % (label, seed))
