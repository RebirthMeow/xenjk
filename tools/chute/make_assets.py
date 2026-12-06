"""Generate the parachute / airship pack for cg_chute.c: MD3 models, textures, shaders and sounds.

    python -I tools/chute/make_assets.py OUT_DIR [--pk3 OUT.pk3]

Everything is procedural (no source art): the ram-air canopy (9 puffed cells on an arched wing, suspension lines,
risers and orange toggles), the rig pack, an original airship (gas envelope over a gondola with a stern ramp, four
engine nacelles, cruciform tail) and its propeller, and the wind / opening / flap / engine sounds.

Model frames: +x forward, +y left, +z up, origin where cg_chute.c places it (canopy: the riser links between the
shoulders; pack: its centre; airship: the hull centre, written at 1/4 scale because MD3 stores +-512 u, drawn x4;
prop: its hub, spinning about x).
"""
import argparse
import math
import os
import struct
import wave
import zipfile

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

# ---------------------------------------------------------------------------------------------------------- MD3


def _enc_normal(n):
    x, y, z = n
    if abs(x) < 1e-6 and abs(y) < 1e-6:
        return 0 if z > 0 else 128
    azimuth = int(round(math.atan2(y, x) * 255 / (2 * math.pi))) & 0xFF
    polar = int(round(math.acos(max(-1.0, min(1.0, z))) * 255 / (2 * math.pi))) & 0xFF
    return (azimuth << 8) | polar   # the renderer reads the high byte as the azimuth, the low byte from +z


class Surface:
    def __init__(self, name, shader):
        self.name, self.shader = name, shader
        self.v, self.n, self.st, self.tris = [], [], [], []

    def vert(self, p, n, st):
        self.v.append(tuple(p))
        ln = math.sqrt(sum(c * c for c in n)) or 1.0
        self.n.append(tuple(c / ln for c in n))
        self.st.append(tuple(st))
        return len(self.v) - 1

    def tri(self, a, b, c):
        self.tris.append((a, b, c))

    def quad(self, a, b, c, d):  # a b c d counter-clockwise seen from the front
        self.tri(a, b, c)
        self.tri(a, c, d)

    def grid(self, P, N, ST, flip=False):
        """P/N/ST: rows x cols nested lists; emits quads between neighbouring samples."""
        rows, cols = len(P), len(P[0])
        idx = [[self.vert(P[r][c], N[r][c], ST[r][c]) for c in range(cols)] for r in range(rows)]
        for r in range(rows - 1):
            for c in range(cols - 1):
                a, b, cc, d = idx[r][c], idx[r][c + 1], idx[r + 1][c + 1], idx[r + 1][c]
                if flip:
                    self.quad(a, d, cc, b)
                else:
                    self.quad(a, b, cc, d)


def write_md3(path, surfaces, scale=1.0):
    """scale divides the coordinates (the model is drawn scaled back up)."""
    surfaces = [s for s in surfaces if s.tris]
    allv = np.array([v for s in surfaces for v in s.v], dtype=np.float64) / scale
    if np.abs(allv).max() >= 511.9:
        raise ValueError(f"{path}: coordinates exceed MD3 range ({np.abs(allv).max():.1f})")
    mins, maxs = allv.min(0), allv.max(0)
    radius = float(np.linalg.norm(allv, axis=1).max())

    frame = struct.pack("<3f3f3ff16s", *mins, *maxs, 0, 0, 0, radius, b"frame0")
    surf_blobs = []
    for s in surfaces:
        nv, nt = len(s.v), len(s.tris)
        ofs_tri = 108
        ofs_shd = ofs_tri + nt * 12
        ofs_st = ofs_shd + 68
        ofs_xyz = ofs_st + nv * 8
        ofs_end = ofs_xyz + nv * 8
        b = bytearray()
        b += struct.pack("<4s64siiiiiiiiii", b"IDP3", s.name.encode()[:63], 0, 1, 1, nv, nt,
                         ofs_tri, ofs_shd, ofs_st, ofs_xyz, ofs_end)
        for t in s.tris:
            b += struct.pack("<3i", *t)
        b += struct.pack("<64si", s.shader.encode()[:63], 0)
        for st in s.st:
            b += struct.pack("<2f", *st)
        for p, n in zip(s.v, s.n):
            q = [int(round(c / scale * 64.0)) for c in p]
            b += struct.pack("<3hH", *q, _enc_normal(n))
        assert len(b) == ofs_end
        surf_blobs.append(bytes(b))

    ofs_frames = 108
    ofs_tags = ofs_frames + len(frame)
    ofs_surfs = ofs_tags
    ofs_end = ofs_surfs + sum(len(b) for b in surf_blobs)
    hdr = struct.pack("<4si64s9i", b"IDP3", 15, os.path.basename(path).encode()[:63], 0, 1, 0,
                      len(surf_blobs), 0, ofs_frames, ofs_tags, ofs_surfs, ofs_end)
    with open(path, "wb") as f:
        f.write(hdr + frame + b"".join(surf_blobs))
    return sum(len(s.tris) for s in surfaces)


# ---------------------------------------------------------------------------------------------------- helpers


def v_add(a, b):
    return tuple(x + y for x, y in zip(a, b))


def v_sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def v_scale(a, s):
    return tuple(x * s for x in a)


def v_cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def v_norm(a):
    ln = math.sqrt(sum(x * x for x in a)) or 1.0
    return tuple(x / ln for x in a)


def atlas(region, s, t, inset=0.6, size=256):
    """region (x0, y0, x1, y1) in texels; s, t in [0, 1]."""
    x0, y0, x1, y1 = region
    x0 += inset
    y0 += inset
    x1 -= inset
    y1 -= inset
    return ((x0 + (x1 - x0) * s) / size, (y0 + (y1 - y0) * t) / size)


def strand(surf, a, b, width, region, tex_size=256):
    """A thin line as two crossed quads (visible from any side)."""
    d = v_norm(v_sub(b, a))
    up = (0, 0, 1) if abs(d[2]) < 0.9 else (1, 0, 0)
    s1 = v_norm(v_cross(d, up))
    s2 = v_norm(v_cross(d, s1))
    for side in (s1, s2):
        h = v_scale(side, width * 0.5)
        n = v_cross(d, side)
        i0 = surf.vert(v_sub(a, h), n, atlas(region, 0, 0, size=tex_size))
        i1 = surf.vert(v_add(a, h), n, atlas(region, 1, 0, size=tex_size))
        i2 = surf.vert(v_add(b, h), n, atlas(region, 1, 1, size=tex_size))
        i3 = surf.vert(v_sub(b, h), n, atlas(region, 0, 1, size=tex_size))
        surf.quad(i0, i1, i2, i3)


def box(surf, center, half, region, tex_size=256, axes=((1, 0, 0), (0, 1, 0), (0, 0, 1))):
    ax = [v_scale(a, h) for a, h in zip(axes, half)]
    for k in range(3):
        for sgn in (-1, 1):
            n = v_scale(axes[k], sgn)
            u, w = ax[(k + 1) % 3], ax[(k + 2) % 3]
            if sgn < 0:
                u, w = w, u
            c = v_add(center, v_scale(ax[k], sgn))
            pts = [v_sub(v_sub(c, u), w), v_sub(v_add(c, u), w), v_add(v_add(c, u), w), v_add(v_sub(c, u), w)]
            ids = [surf.vert(p, n, atlas(region, st[0], st[1], size=tex_size))
                   for p, st in zip(pts, ((0, 0), (1, 0), (1, 1), (0, 1)))]
            surf.quad(*ids)


# ------------------------------------------------------------------------------------------------- canopy

# texture atlas (256 x 256) regions shared by the canopy and the pack
R_TOP = (0, 0, 128, 128)
R_BOTTOM = (128, 0, 256, 128)
R_MOUTH = (0, 128, 64, 192)
R_LINE = (64, 128, 128, 192)
R_TOGGLE = (128, 128, 192, 192)
R_PACK = (192, 128, 256, 192)
R_STRAP = (0, 192, 64, 256)
R_TAB = (64, 192, 128, 256)
R_WEB = (128, 192, 192, 256)

CELLS = 9
SPAN = 150.0          # half span along the arc
ARC_R = 270.0         # arc radius (anhedral)
TOP_Z = 205.0         # canopy top above the riser links
LE_X, TE_X = 42.0, -66.0
LINK_Z = 18.0         # line links above the shoulder straps
LINK_Y = 10.0


def _airfoil(u, chord):
    """Upper / lower offsets (from the mean line) for chord fraction u (0 leading edge)."""
    t = 0.17
    yt = 5 * t * chord * (0.2969 * math.sqrt(max(u, 0)) - 0.1260 * u - 0.3516 * u * u + 0.2843 * u ** 3
                          - 0.1036 * u ** 4)
    camber = 0.035 * chord * 4 * u * (1 - u)
    return camber + yt, camber - yt * 0.55


def _arc_point(span_pos, x, h):
    """A point on the arched wing: span_pos along the arc, x along the chord, h out of the arc surface."""
    th = span_pos / ARC_R
    r = ARC_R + h
    return (x, r * math.sin(th), TOP_Z - ARC_R + r * math.cos(th)), (0.0, math.sin(th), math.cos(th))


def build_canopy():
    chord = LE_X - TE_X
    top = Surface("canopy_top", "models/xenjk/chute/canopy")
    bot = Surface("canopy_bottom", "models/xenjk/chute/canopy")
    mouth = Surface("canopy_mouth", "models/xenjk/chute/canopy")
    lines = Surface("canopy_lines", "models/xenjk/chute/lines")
    nu, ns = 16, 7
    cell_w = 2 * SPAN / CELLS
    rib_pos = [-SPAN + i * cell_w for i in range(CELLS + 1)]

    for c in range(CELLS):
        P_t, N_t, S_t, P_b, N_b, S_b = [], [], [], [], [], []
        for iu in range(nu + 1):
            u = (iu / nu) ** 1.6  # denser at the leading edge
            x = LE_X - u * chord
            up, lo = _airfoil(u, chord)
            rt, rn, rst, rb, rbn, rbs = [], [], [], [], [], []
            for js in range(ns + 1):
                s = js / ns
                sp = rib_pos[c] + s * cell_w
                puff = math.sin(math.pi * s) * (up - lo) * 0.28 * (1 - 0.5 * u)
                p, n = _arc_point(sp, x, up + puff)
                rt.append(p)
                # normal: the arc normal tilted by the airfoil slope and the cell bulge
                bulge = math.cos(math.pi * s) * 0.6
                th = sp / ARC_R
                tang = (0.0, math.cos(th), -math.sin(th))
                fwd = 0.8 if u < 0.15 else 0.0
                rn.append(v_norm(v_add(v_add(n, v_scale(tang, -bulge)), (fwd, 0, 0))))
                rst.append(atlas(R_TOP, s, u))
                if u >= 0.07:  # the ram-air mouth: the lower skin starts behind the leading edge
                    pb, nb = _arc_point(sp, x, lo - puff * 0.35)
                    rb.append(pb)
                    rbn.append(v_scale(nb, -1))
                    rbs.append(atlas(R_BOTTOM, s, u))
            P_t.append(rt)
            N_t.append(rn)
            S_t.append(rst)
            if rb:
                P_b.append(rb)
                N_b.append(rbn)
                S_b.append(rbs)
        top.grid(P_t, N_t, S_t, flip=True)
        bot.grid(P_b, N_b, S_b)
        # dark cell mouth just inside the opening
        u0 = 0.07
        x0 = LE_X - u0 * chord - 2.0
        up, lo = _airfoil(u0, chord)
        mp, mn, ms = [], [], []
        for k in range(2):
            row, rown, rows = [], [], []
            for js in range(ns + 1):
                s = js / ns
                sp = rib_pos[c] + s * cell_w
                h = (lo if k == 0 else up) + (math.sin(math.pi * s) * (up - lo) * 0.2 if k else 0)
                p, n = _arc_point(sp, x0, h)
                row.append(p)
                rown.append((1, 0, 0))
                rows.append(atlas(R_MOUTH, s, k))
            mp.append(row)
            mn.append(rown)
            ms.append(rows)
        mouth.grid(mp, mn, ms, flip=True)

    # wing-tip end caps (the stabilisers), a fan over the airfoil outline
    for sp, sgn in ((-SPAN, -1), (SPAN, 1)):
        outline = []
        for iu in range(nu + 1):
            u = (iu / nu) ** 1.6
            up, _ = _airfoil(u, chord)
            outline.append(_arc_point(sp, LE_X - u * chord, up)[0])
        for iu in range(nu, -1, -1):
            u = (iu / nu) ** 1.6
            if u < 0.07:
                continue
            _, lo = _airfoil(u, chord)
            outline.append(_arc_point(sp, LE_X - u * chord, lo)[0])
        th = sp / ARC_R
        n = (0.0, sgn * math.cos(th), -sgn * math.sin(th))
        cx = tuple(sum(p[i] for p in outline) / len(outline) for i in range(3))
        ci = bot.vert(cx, n, atlas(R_BOTTOM, 0.5, 0.5))
        ids = [bot.vert(p, n, atlas(R_BOTTOM, 0.0, i / len(outline))) for i, p in enumerate(outline)]
        for i in range(len(ids)):
            a, b = ids[i], ids[(i + 1) % len(ids)]
            if sgn > 0:
                bot.tri(ci, a, b)
            else:
                bot.tri(ci, b, a)

    # suspension lines: from each rib's lower surface at four chord stations to the link on its side
    for sp in rib_pos:
        link = (0.0, LINK_Y if sp > 0 else -LINK_Y, LINK_Z)
        for u in (0.12, 0.36, 0.6, 0.84):
            _, lo = _airfoil(u, chord)
            p, _ = _arc_point(sp, LE_X - u * chord, lo)
            strand(lines, link, p, 0.55, R_LINE)
    # brake lines from the trailing edge of the outer ribs down to the toggles
    toggles = []
    for sgn in (-1, 1):
        tg = (-1.0, sgn * (LINK_Y + 1.0), 11.0)
        toggles.append(tg)
        for sp in rib_pos:
            if sp * sgn > SPAN * 0.3:
                _, lo = _airfoil(1.0, chord)
                p, _ = _arc_point(sp, TE_X, lo)
                strand(lines, tg, p, 0.45, R_LINE)
    # risers (webbing) from the shoulders up to the links, and the orange toggles
    web = Surface("risers", "models/xenjk/chute/canopy")
    for sgn in (-1, 1):
        strand(web, (0.0, sgn * 8.0, -3.0), (0.0, sgn * LINK_Y, LINK_Z), 2.4, R_WEB)
        box(web, toggles[(sgn + 1) // 2], (0.9, 1.0, 2.6), R_TOGGLE)
        box(web, (0.0, sgn * LINK_Y, LINK_Z), (0.8, 0.8, 0.8), R_LINE)
    return [top, bot, mouth, web, lines]


def build_pack():
    s = Surface("pack", "models/xenjk/chute/pack")
    # a slim, flat rig from the shoulder blades to the lower back (as Cloud's in the Revelation trailer): a rounded
    # slab, x depth 5, y width 12.4, z height 16 (shoulder blades to mid back). Its texture is projected flat from
    # behind (pack.tga).
    hx, hy, hz, e = 2.6, 6.2, 8.0, 0.3
    nl, nm = 16, 24

    def sgnp(v, p):
        return math.copysign(abs(v) ** p, v)

    P, N, ST = [], [], []
    for i in range(nl + 1):
        lat = -math.pi / 2 + math.pi * i / nl
        row, rown, rowst = [], [], []
        for j in range(nm + 1):
            lon = -math.pi + 2 * math.pi * j / nm
            x = hx * sgnp(math.cos(lat), e) * sgnp(math.cos(lon), e)
            y = hy * sgnp(math.cos(lat), e) * sgnp(math.sin(lon), e)
            z = hz * sgnp(math.sin(lat), e)
            nx = sgnp(math.cos(lat), 2 - e) * sgnp(math.cos(lon), 2 - e) / hx
            ny = sgnp(math.cos(lat), 2 - e) * sgnp(math.sin(lon), 2 - e) / hy
            nz = sgnp(math.sin(lat), 2 - e) / hz
            row.append((x, y, z))
            rown.append((nx, ny, nz))
            # seen from behind the rider's left (+y) is on the left of the picture
            rowst.append(((hy - y) / (2 * hy), (hz - z) / (2 * hz)))
        P.append(row)
        N.append(rown)
        ST.append(rowst)
    s.grid(P, N, ST)
    straps = Surface("pack_straps", "models/xenjk/chute/canopy")
    # shoulder straps over the shoulders to the chest. cg_chute.c hangs the pack's centre 7 u behind the thoracic
    # bone and 1.5 u above it: the shoulder tops are about x 7, z 6 here (the straps hug them, never above), the
    # chest front about x 12.5
    for sgn in (-1, 1):
        pts = [(2.2, sgn * 4.2, 5.5), (5.5, sgn * 5.0, 6.3), (9.5, sgn * 5.0, 5.8), (12.3, sgn * 4.6, 2.5),
               (12.8, sgn * 4.4, -3.5), (12.3, sgn * 4.4, -8.0)]
        for a, b in zip(pts, pts[1:]):
            strand(straps, a, b, 2.0, R_STRAP)
    return [s, straps]


def pack_texture(path):
    """Navy rig with a maroon panel down the middle, two round marks at the top and light stitching."""
    W, H, k = 128, 256, 4  # drawn 4x and scaled down (smooth edges)
    img = Image.new("RGB", (W * k, H * k), (36, 40, 56))
    d = ImageDraw.Draw(img)
    rng = np.random.default_rng(5)

    def P(u, v):
        return (u * W * k, v * H * k)

    # darker rim (the sides and the rounded edges)
    for t in range(12):
        c = 36 - (12 - t) * 2
        d.rounded_rectangle((*P(0.0 + t * 0.008, 0.0 + t * 0.004), *P(1.0 - t * 0.008, 1.0 - t * 0.004)),
                            radius=40 * k, outline=(max(c, 14), max(c + 4, 16), max(c + 14, 24)), width=k)
    panel = [P(0.22, 0.13), P(0.78, 0.13), P(0.78, 0.52), P(0.5, 0.86), P(0.22, 0.52)]
    d.polygon(panel, fill=(104, 34, 46))
    for cu in (0.31, 0.69):
        cx, cy = P(cu, 0.215)
        r = 0.105 * W * k
        d.ellipse((cx - r, cy - r, cx + r, cy + r), fill=(128, 44, 58), outline=(176, 180, 190), width=2 * k)
    stitch = (172, 176, 188)
    d.line(panel + [panel[0]], fill=stitch, width=2 * k)
    d.line((P(0.5, 0.13), P(0.5, 0.86)), fill=stitch, width=2 * k)
    d.line((P(0.22, 0.13), P(0.5, 0.86)), fill=stitch, width=k)
    d.line((P(0.78, 0.13), P(0.5, 0.86)), fill=stitch, width=k)
    d.line((P(0.22, 0.43), P(0.78, 0.43)), fill=stitch, width=k)
    d.line((P(0.12, 0.06), P(0.88, 0.06)), fill=(60, 66, 86), width=2 * k)  # the top flap seam
    img = img.resize((W, H), Image.LANCZOS)
    a = np.asarray(img).astype(np.float32) * (1 + rng.normal(0, 0.03, (H, W, 1)))
    Image.fromarray(np.clip(a, 0, 255).astype(np.uint8)).save(path)


def canopy_texture(path):
    img = Image.new("RGB", (256, 256))
    px = img.load()
    rng = np.random.default_rng(7)
    noise = rng.normal(0, 1, (256, 256))
    for y in range(256):
        for x in range(256):
            n = noise[y, x]
            if x < 128 and y < 128:  # top: red, seams at the ribs, a sheen band
                s, u = x / 127.0, y / 127.0
                seam = min(s, 1 - s)
                v = 1.0 - 0.35 * math.exp(-seam * 60) + 0.10 * math.exp(-((u - 0.25) / 0.12) ** 2)
                v += n * 0.015
                px[x, y] = (int(min(255, 196 * v)), int(min(255, 26 * v)), int(min(255, 30 * v)))
            elif y < 128:  # underside: deeper red
                s = (x - 128) / 127.0
                seam = min(s, 1 - s)
                v = 0.72 - 0.25 * math.exp(-seam * 50) + n * 0.015
                px[x, y] = (int(150 * v), int(18 * v), int(24 * v))
            elif y < 192:
                if x < 64:
                    px[x, y] = (22, 6, 8)  # cell mouth
                elif x < 128:
                    px[x, y] = (205, 205, 200)  # lines
                elif x < 192:
                    px[x, y] = (245, 120, 20)  # toggles
                else:  # pack: dark slate nylon with a stitched panel line
                    v = 1.0 + n * 0.04 - (0.25 if (x - 192) % 21 == 0 or (y - 128) % 21 == 0 else 0.0)
                    px[x, y] = (int(64 * v), int(68 * v), int(76 * v))
            else:
                if x < 64:
                    px[x, y] = (24, 24, 26)  # straps
                elif x < 128:
                    px[x, y] = (200, 20, 26)  # red handle
                elif x < 192:
                    v = 1.0 + n * 0.05  # riser webbing
                    px[x, y] = (int(42 * v), int(40 * v), int(38 * v))
                else:
                    px[x, y] = (128, 128, 128)
    img.save(path)


# ------------------------------------------------------------------------------------------------- airship

A_SCALE = 4.0  # model coordinates are stored / 4 and drawn x4
# 512 x 512 atlas
AR_CANVAS = (0, 0, 256, 256)
AR_HULL = (256, 0, 512, 128)
AR_DECK = (256, 128, 512, 256)
AR_BRASS = (0, 256, 128, 384)
AR_WINDOW = (128, 256, 384, 320)
AR_DARK = (384, 256, 512, 384)
AR_FIN = (0, 384, 256, 512)
AR_STEEL = (256, 384, 384, 512)
AR_RAMP = (384, 384, 512, 512)


def at(region, s, t):
    return atlas(region, s, t, inset=1.0, size=512)


def lathe(surf, profile, region, segs=28, axis_center=(0, 0, 0), sscale=(1.0, 1.0)):
    """Surface of revolution about the x axis. profile: list of (x, r)."""
    P, N, ST = [], [], []
    xs = [p[0] for p in profile]
    total = sum(math.dist((profile[i][0], profile[i][1]), (profile[i + 1][0], profile[i + 1][1]))
                for i in range(len(profile) - 1)) or 1.0
    acc = 0.0
    for i, (x, r) in enumerate(profile):
        if i:
            acc += math.dist((profile[i - 1][0], profile[i - 1][1]), (x, r))
        # profile slope for the normal
        j0, j1 = max(0, i - 1), min(len(profile) - 1, i + 1)
        dx = profile[j1][0] - profile[j0][0]
        dr = profile[j1][1] - profile[j0][1]
        row, rown, rowst = [], [], []
        for k in range(segs + 1):
            a = 2 * math.pi * k / segs
            ca, sa = math.cos(a), math.sin(a)
            p = (axis_center[0] + x, axis_center[1] + r * ca * sscale[0], axis_center[2] + r * sa * sscale[1])
            n = (-dr, dx * ca, dx * sa)
            row.append(p)
            rown.append(n)
            rowst.append(at(region, k / segs, acc / total))
        P.append(row)
        N.append(rown)
        ST.append(rowst)
    surf.grid(P, N, ST, flip=True)
    del xs


def plate(surf, pts, n, region, thick=0.0):
    """A flat polygon (convex, counter-clockwise seen from n), optionally doubled for both sides."""
    c = tuple(sum(p[i] for p in pts) / len(pts) for i in range(3))
    for side in ((1,) if not thick else (1, -1)):
        off = v_scale(n, thick * 0.5 * side)
        nn = v_scale(n, side)
        ci = surf.vert(v_add(c, off), nn, at(region, 0.5, 0.5))
        ids = [surf.vert(v_add(p, off), nn, at(region, (math.cos(2 * math.pi * i / len(pts)) + 1) / 2,
                                                  (math.sin(2 * math.pi * i / len(pts)) + 1) / 2))
               for i, p in enumerate(pts)]
        for i in range(len(ids)):
            a, b = ids[i], ids[(i + 1) % len(ids)]
            if side > 0:
                surf.tri(ci, a, b)
            else:
                surf.tri(ci, b, a)


def build_airship():
    env = Surface("envelope", "models/xenjk/airship/airship")
    hull = Surface("gondola", "models/xenjk/airship/airship")
    misc = Surface("fittings", "models/xenjk/airship/airship")
    # gas envelope: round nose, long tapering tail; centre line at z +250
    prof = []
    for i in range(48):
        u = i / 47
        x = 1010 - u * 2080
        if x > 120:
            r = 330 * math.sqrt(max(0.0, 1 - ((x - 120) / 890) ** 2))
        else:
            r = 330 * max(0.0, 1 - ((120 - x) / 1190) ** 2) ** 0.62
        prof.append((x, max(r, 0.5)))
    lathe(env, prof, AR_CANVAS, segs=32, axis_center=(0, 0, 250))

    # gondola: a lofted boat hull from x -830 (open stern) to 780 (bow), keel z -280, deck z -110
    nx, nr = 30, 14
    P, N, ST = [], [], []
    for i in range(nx + 1):
        u = i / nx
        x = -830 + u * 1610
        w = 128 * (1 - max(0.0, (x - 420) / 360) ** 2) if x > 420 else 128 * (0.86 + 0.14 * math.sin(math.pi * min(1, u * 2)))
        keel = -280 + 60 * max(0.0, (x - 500) / 280) ** 2
        row, rown, rowst = [], [], []
        for k in range(nr + 1):
            a = math.pi * k / nr  # 0: starboard deck edge, pi: port deck edge, through the keel
            y = -w * math.cos(a)
            zb = keel + ( -110 - keel) * (1 - math.sin(a) ** 0.8)
            row.append((x, y, zb))
            rown.append((0.0, -math.cos(a), -math.sin(a) * 0.9 + 0.1))
            rowst.append(at(AR_HULL, u * 4 % 1.0 if False else u, k / nr))
        P.append(row)
        N.append(rown)
        ST.append(rowst)
    hull.grid(P, N, ST, flip=True)
    # deck
    deck = []
    for i in range(nx + 1):
        x = P[i][0][0]
        deck.append(([P[i][0], P[i][-1]], x))
    for i in range(nx):
        a0, b0 = deck[i][0]
        a1, b1 = deck[i + 1][0]
        ids = [hull.vert(p, (0, 0, 1), at(AR_DECK, s, t)) for p, (s, t) in
               zip((a0, b0, b1, a1), ((0, i / nx), (1, i / nx), (1, (i + 1) / nx), (0, (i + 1) / nx)))]
        hull.quad(ids[0], ids[3], ids[2], ids[1])
    # stern transom with the dark hold behind the ramp
    stern = P[0]
    plate(misc, [stern[k] for k in range(nr + 1)], (-1, 0, 0), AR_DARK)
    # stern ramp, lowered: from the transom foot back and slightly down (riders stand at x -860, feet z -276)
    rw = 120
    box(misc, (-880, 0, -280), (58, rw, 4), AR_RAMP, tex_size=512)
    for sgn in (-1, 1):  # ramp chains
        strand(misc, (-930, sgn * (rw - 6), -276), (-835, sgn * (rw - 6), -150), 3.0, AR_STEEL, tex_size=512)
    # cabin with a window band
    box(misc, (80, 0, -60), (380, 88, 50), AR_WINDOW, tex_size=512)
    box(misc, (80, 0, -6), (395, 96, 6), AR_STEEL, tex_size=512)
    # pylons from the deck up to the envelope
    for x in (-500, -80, 340):
        for sgn in (-1, 1):
            strand(misc, (x, sgn * 80, -110), (x + 40, sgn * 160, 0), 22, AR_STEEL, tex_size=512)
    # outriggers and engine nacelles (props: cg_chute.c, at the nacelle fronts x 260 / -420, y +-470, z -40)
    for xf in (260, -420):
        for sgn in (-1, 1):
            y = sgn * 470
            strand(misc, (xf - 110, sgn * 110, -150), (xf - 110, y, -40), 24, AR_STEEL, tex_size=512)
            nprof = [(-0.0, 30), (-10, 44), (-60, 52), (-150, 48), (-205, 30), (-222, 6)]
            lathe(misc, [(xf + x, r) for x, r in nprof], AR_BRASS, segs=18, axis_center=(0, y, -40))
    # cruciform tail on the envelope
    for ang in (0, 90, 180, 270):
        a = math.radians(ang)
        d = (0.0, math.cos(a), math.sin(a))
        root0 = (-760, 0, 250)
        pts = []
        for x, out in ((-700, 150), (-930, 150), (-1040, 520), (-900, 520)):
            pts.append((x, d[1] * out, 250 + d[2] * out))
        n = v_norm(v_cross(v_sub(pts[1], pts[0]), v_sub(pts[2], pts[0])))
        plate(misc, pts, n, AR_FIN, thick=10)
        del root0
    # bow figure: a brass ring and a lantern
    lathe(misc, [(780, 0.5), (800, 26), (830, 26), (850, 0.5)], AR_BRASS, segs=14, axis_center=(0, 0, -170))
    return [env, hull, misc]


def build_prop():
    s = Surface("prop", "models/xenjk/airship/airship")
    lathe(s, [(18, 0.5), (14, 14), (0, 18), (-14, 16), (-18, 0.5)], AR_BRASS, segs=12)
    for k in range(3):
        a = 2 * math.pi * k / 3
        root = (0.0, 14 * math.cos(a), 14 * math.sin(a))
        tip = (0.0, 92 * math.cos(a), 92 * math.sin(a))
        side = (0.0, -math.sin(a), math.cos(a))
        pitch = (1.0, 0.0, 0.0)
        pts = [v_add(root, v_scale(side, 9)), v_add(tip, v_scale(side, 6)),
               v_add(tip, v_scale(side, -6)), v_add(root, v_scale(side, -9))]
        pts = [v_add(p, v_scale(pitch, 4 if i in (0, 1) else -4)) for i, p in enumerate(pts)]
        n = v_norm(v_cross(v_sub(pts[1], pts[0]), v_sub(pts[3], pts[0])))
        plate(s, pts, n, AR_STEEL, thick=3)
    return [s]


def airship_texture(path):
    W = 512
    img = Image.new("RGB", (W, W), (128, 128, 128))
    d = ImageDraw.Draw(img)
    rng = np.random.default_rng(11)
    # canvas envelope: ivory gores, seams, a burgundy band round the middle and the nose
    can = np.zeros((256, 256, 3))
    s = np.linspace(0, 1, 256)[None, :]  # around
    t = np.linspace(0, 1, 256)[:, None]  # along (nose 0 -> tail 1)
    base = np.array([226, 216, 192]) / 255.0
    seam = 1 - 0.22 * np.exp(-((s * 16) % 1.0 - 0.5) ** 2 / 0.0012 * 0 - (np.minimum((s * 16) % 1.0, 1 - (s * 16) % 1.0) * 40))
    shade = 0.92 + 0.08 * np.cos(2 * np.pi * s)
    band = np.exp(-((t - 0.42) / 0.035) ** 2) + np.exp(-((t - 0.47) / 0.012) ** 2)
    nose = (t < 0.06).astype(float)
    col = base[None, None, :] * (seam * shade)[..., None] * np.ones((256, 256, 1))
    burg = np.array([0.45, 0.07, 0.1])
    mix = np.clip(band + nose, 0, 1)[..., None] * np.ones((1, 256, 1))
    col = col * (1 - mix) + burg[None, None, :] * mix * (seam * shade)[..., None]
    col *= (1 + rng.normal(0, 0.02, (256, 256, 1)))
    img.paste(Image.fromarray(np.clip(col * 255, 0, 255).astype(np.uint8)), (0, 0))
    # hull: dark teal planking
    for y in range(0, 128, 8):
        v = 0.9 + 0.1 * rng.random()
        d.rectangle((256, y, 511, y + 7), fill=(int(34 * v), int(62 * v), int(66 * v)))
        d.line((256, y, 511, y), fill=(18, 30, 32))
    for x in range(256, 512, 32):
        d.line((x, 0, x, 127), fill=(24, 40, 44))
    # deck: warm wood
    for x in range(256, 512, 10):
        v = 0.85 + 0.15 * rng.random()
        d.rectangle((x, 128, x + 9, 255), fill=(int(150 * v), int(108 * v), int(70 * v)))
        d.line((x, 128, x, 255), fill=(70, 48, 30))
    # brass
    d.rectangle((0, 256, 127, 383), fill=(176, 138, 64))
    for y in range(256, 384, 16):
        d.line((0, y, 127, y), fill=(120, 90, 40))
    # window band: dark teal with lit windows
    d.rectangle((128, 256, 383, 319), fill=(30, 52, 56))
    for x in range(136, 380, 22):
        d.rectangle((x, 270, x + 12, 300), fill=(250, 214, 140))
        d.rectangle((x, 270, x + 12, 274), fill=(140, 110, 70))
    d.rectangle((384, 256, 511, 383), fill=(14, 12, 12))
    # fins: burgundy and ivory stripes
    for y in range(384, 512, 16):
        d.rectangle((0, y, 255, y + 15), fill=(118, 22, 30) if (y // 16) % 2 else (220, 210, 186))
    d.rectangle((256, 384, 383, 511), fill=(82, 84, 88))
    for x in range(384, 512, 12):
        d.rectangle((x, 384, x + 5, 511), fill=(110, 112, 104))
        d.rectangle((x + 6, 384, x + 11, 511), fill=(92, 94, 88))
    img.save(path)


# --------------------------------------------------------------------------------------------------- sounds

SR = 22050


def _write_wav(path, x):
    x = np.clip(x, -1, 1)
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes((x * 32000).astype("<i2").tobytes())


def _lowpass(x, fc):
    a = math.exp(-2 * math.pi * fc / SR)
    y = np.empty_like(x)
    acc = 0.0
    for i, v in enumerate(x):
        acc = (1 - a) * v + a * acc
        y[i] = acc
    return y


def _bandnoise(n, lo, hi, rng):
    x = rng.normal(0, 1, n)
    f = np.fft.rfft(x)
    fr = np.fft.rfftfreq(n, 1 / SR)
    f[(fr < lo) | (fr > hi)] = 0
    f *= 1 / np.sqrt(np.maximum(fr, 20) / 200)  # pinkish
    y = np.fft.irfft(f, n)
    return y / (np.abs(y).max() + 1e-9)


def _loop(x, fade):
    """Crossfade the tail into the head so the file loops without a click."""
    n = len(x) - fade
    out = x[:n].copy()
    r = np.linspace(0, 1, fade)
    out[:fade] = x[:fade] * r + x[n:] * (1 - r)
    return out


def make_sounds(out):
    rng = np.random.default_rng(3)
    os.makedirs(os.path.join(out, "sound/xenjk/chute"), exist_ok=True)
    os.makedirs(os.path.join(out, "sound/xenjk/airship"), exist_ok=True)
    # skydive wind: roaring broadband with slow gusts
    n = SR * 5
    w = _bandnoise(n + SR // 2, 60, 5000, rng)
    t = np.arange(len(w)) / SR
    gust = 0.75 + 0.25 * np.sin(2 * np.pi * 0.4 * t) * np.sin(2 * np.pi * 0.13 * t + 1)
    _write_wav(os.path.join(out, "sound/xenjk/chute/wind.wav"), _loop(w * gust * 0.8, SR // 2))
    # canopy: soft air with fabric flutter
    n = SR * 4
    f = _bandnoise(n + SR // 2, 150, 3000, rng)
    t = np.arange(len(f)) / SR
    flutter = 0.55 + 0.45 * np.abs(np.sin(2 * np.pi * 7.5 * t + np.sin(2 * np.pi * 0.7 * t) * 2))
    _write_wav(os.path.join(out, "sound/xenjk/chute/flap.wav"), _loop(f * flutter * 0.35, SR // 2))
    # opening: a rising whoosh, then the snap of the canopy filling
    n = int(SR * 1.4)
    t = np.arange(n) / SR
    whoosh = _bandnoise(n, 200, 6000, rng) * np.clip(t / 0.45, 0, 1) ** 2 * (t < 0.5)
    snap_t = np.clip(t - 0.45, 0, None)
    thump = np.sin(2 * np.pi * (70 + 40 * np.exp(-snap_t * 30)) * snap_t) * np.exp(-snap_t * 9) * (t >= 0.45)
    crack = _bandnoise(n, 300, 8000, rng) * np.exp(-snap_t * 14) * (t >= 0.45)
    rustle = _bandnoise(n, 400, 6000, rng) * np.exp(-snap_t * 3) * 0.2 * (t >= 0.45)
    _write_wav(os.path.join(out, "sound/xenjk/chute/open.wav"), whoosh * 0.5 + thump * 0.9 + crack * 0.6 + rustle)
    # stow: fabric settling
    n = int(SR * 1.2)
    t = np.arange(n) / SR
    st = _bandnoise(n, 300, 5000, rng) * np.exp(-t * 3) * (0.6 + 0.4 * np.abs(np.sin(2 * np.pi * 5 * t)))
    _write_wav(os.path.join(out, "sound/xenjk/chute/stow.wav"), st * 0.5)
    # airship engines: low drone with propeller chop (whole cycles in 3 s so it loops)
    n = SR * 3
    t = np.arange(n) / SR
    drone = sum(np.sin(2 * np.pi * f0 * t + k) / (k + 1) for k, f0 in enumerate((46, 92, 138, 184)))
    chop = 0.6 + 0.4 * np.sin(2 * np.pi * 23 * t) ** 2
    hiss = _bandnoise(n, 80, 1200, rng)
    _write_wav(os.path.join(out, "sound/xenjk/airship/engines.wav"), (drone * 0.35 * chop + hiss * 0.15) * 0.8)
    # web shot: a short bright zip falling in pitch, then a soft slap as it sticks
    os.makedirs(os.path.join(out, "sound/xenjk/swing"), exist_ok=True)
    n = int(SR * 0.35)
    t = np.arange(n) / SR
    zip_ = _bandnoise(n, 1500, 9000, rng) * np.exp(-t * 22) * np.clip(t / 0.004, 0, 1)
    chirp = np.sin(2 * np.pi * (2600 * t - 3800 * t * t)) * np.exp(-t * 30) * 0.35
    stick_t = np.clip(t - 0.07, 0, None)
    slap = _bandnoise(n, 200, 2500, rng) * np.exp(-stick_t * 40) * (t >= 0.07) * 0.5
    _write_wav(os.path.join(out, "sound/xenjk/swing/thwip.wav"), (zip_ * 0.6 + chirp + slap) * 0.8)


# ----------------------------------------------------------------------------------------------------- main

SHADERS = """// xenjk parachute and airship (tools/chute/make_assets.py)
models/xenjk/chute/canopy
{
	cull none
	{
		map models/xenjk/chute/chute.tga
		rgbGen lightingDiffuse
	}
}

models/xenjk/chute/pack
{
	{
		map models/xenjk/chute/pack.tga
		rgbGen lightingDiffuse
	}
}

models/xenjk/chute/lines
{
	cull none
	{
		map models/xenjk/chute/chute.tga
		rgbGen lightingDiffuse
	}
}

models/xenjk/airship/airship
{
	cull none
	{
		map models/xenjk/airship/airship.tga
		rgbGen lightingDiffuse
	}
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--pk3")
    a = ap.parse_args()
    out = a.out
    for d in ("models/xenjk/chute", "models/xenjk/airship", "shaders"):
        os.makedirs(os.path.join(out, d), exist_ok=True)
    n = write_md3(os.path.join(out, "models/xenjk/chute/canopy.md3"), build_canopy())
    print("canopy", n, "tris")
    n = write_md3(os.path.join(out, "models/xenjk/chute/pack.md3"), build_pack())
    print("pack", n, "tris")
    n = write_md3(os.path.join(out, "models/xenjk/airship/airship.md3"), build_airship(), scale=A_SCALE)
    print("airship", n, "tris")
    n = write_md3(os.path.join(out, "models/xenjk/airship/prop.md3"), build_prop())
    print("prop", n, "tris")
    canopy_texture(os.path.join(out, "models/xenjk/chute/chute.tga"))
    pack_texture(os.path.join(out, "models/xenjk/chute/pack.tga"))
    airship_texture(os.path.join(out, "models/xenjk/airship/airship.tga"))
    with open(os.path.join(out, "shaders/xenjk_chute.shader"), "w", newline="\r\n") as f:
        f.write(SHADERS)
    make_sounds(out)
    if a.pk3:
        with zipfile.ZipFile(a.pk3, "w", zipfile.ZIP_DEFLATED) as z:
            for root, _, files in os.walk(out):
                for fn in files:
                    p = os.path.join(root, fn)
                    z.write(p, os.path.relpath(p, out).replace(os.sep, "/"))
        print("wrote", a.pk3)


if __name__ == "__main__":
    main()
