# ===========================================================================
# Copyright (C) 2026, xenjk contributors
#
# This file is part of xenjk, an OpenJK derivative.
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of the GNU General Public License version 2 as
# published by the Free Software Foundation.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program; if not, see <http://www.gnu.org/licenses/>.
# ===========================================================================
"""gltf2scene.py -- a levelport glTF's render nodes -> a render scene (maps/<map>.xscn + its images,
zz_<map>_scene.pk3), the render layer beside the gameplay BSP that `gltf2map.py --no-render` compiles from the same
file (levelport.md, "Two layers").

    python tools/levelport/gltf2scene.py <level.glb> <map> --out <dir> [--env <file.xenv>] [--cache <dir>]

Render nodes are the ones gltf2map draws: a mesh with no `lp` role (or `lp: render`), not under an `lp: ignore` node.
Each glTF mesh becomes one scene mesh, drawn once per node that uses it (instances), so a kit placed 6,000 times is
stored once. Space: glTF metres, Y up -> game units, Quake axes (levelport.gltf_to_q3, the asset's units_per_metre).

LOD chains: a mesh's extras `lp_lods` lists the glTF meshes of its coarser LODs (finest first, LOD 0 being the mesh
itself), and `lp_lod_screen` optionally their screen shares (the renderer draws a LOD while the mesh's bounding sphere
spans at least that share of the view height; default 0.08 halving, the last 0). Those meshes are not drawn on their own.

Materials (glTF metal/rough): baseColorTexture -> albedo (with alpha for MASK -> cutout, BLEND -> blend),
normalTexture -> normal (OpenGL, green up, as levelport writes them), occlusionTexture / metallicRoughnessTexture ->
ORM (occlusion R, roughness G, metal B; the factors when there is no texture); doubleSided -> flag 1;
emissiveTexture / emissiveFactor -> the emissive kind; extras `lp_water` ({color, normal, roughness, opacity}) -> the
renderer's water mode (flag 0x80, maps/<map>.xwat). KHR_lights_punctual point and spot lights become scene lights.
"""
import argparse
import io
import json
import math
import struct
import sys
import time
import zipfile
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import gltfio  # noqa: E402
import levelport as lp  # noqa: E402
import pk3write  # noqa: E402
from xscn import SCENE_KIND, SCENE_VERT, SceneImages, snorm8, vertex_frame, xscn_blob  # noqa: E402

P = np.array([[1, 0, 0], [0, 0, -1], [0, 1, 0]], float)      # glTF axes -> Quake axes (lp.gltf_to_q3)
LOD_SCREEN = 0.08
WATER_FLAG = 0x80
# maps/<map>.xwat fields (cp2gltf WATER_XWAT_FIELDS): visibility m, shore m, ripple tile m, speed, heading,
# roughness (0: the ORM's), normal strength, foam band, foam intensity
WATER_XWAT = (1.2, 0.4, 4.0, 0.08, 0.0, 0.0, 0.8, 0.0, 0.0)
WATER_XWAT_NAMES = ('visibility', 'shore', 'tile', 'speed', 'heading', 'roughness', 'normal', 'foam_band', 'foam')


def lod_screens(n, base=LOD_SCREEN):
    return [base * 0.5 ** k if k < n - 1 else 0.0 for k in range(n)]


class Materials:
    def __init__(self, doc, images, max_size):
        self.doc, self.images, self.max_size = doc, images, max_size
        self.recs, self.index, self.info, self.water = [], {}, [], []
        self._img = {}

    def image(self, tex_idx):
        """a glTF texture's pixels (uint8 HxWxC), at most max_size a side"""
        if tex_idx not in self._img:
            im = Image.open(io.BytesIO(self.doc.texture_bytes(tex_idx)))
            im = im.convert('RGBA' if im.mode in ('RGBA', 'LA', 'P') else 'RGB')
            if max(im.size) > self.max_size:
                k = self.max_size / max(im.size)
                im = im.resize((max(4, round(im.size[0] * k)), max(4, round(im.size[1] * k))), Image.LANCZOS)
            self._img[tex_idx] = np.asarray(im)
        return self._img[tex_idx]

    def impact_field(self, tex_idx):
        """Filter four independent channels before the generic DDS writer.

        The fourth channel stores aeration, not opacity. Premultiplying it
        into velocity during a resize destroys currents in clear water.
        """
        im = Image.open(io.BytesIO(self.doc.texture_bytes(tex_idx)))
        if im.mode != 'RGBA':
            raise ValueError('Impact water requires an RGBA velocity, distance and foam field')
        scale = min(1., self.max_size / max(im.size))
        size = tuple(1 << max(0, round(dim * scale).bit_length()-1) for dim in im.size)
        if im.size == size:
            return np.asarray(im)
        return np.stack([np.asarray(c.resize(size, Image.LANCZOS)) for c in im.split()], axis=-1)

    def get(self, mi):
        """the scene material of glTF material mi (None: a plain grey)"""
        if mi in self.index:
            return self.index[mi]
        m = self.doc.materials[mi] if mi is not None else {}
        name = m.get('name', 'none')
        pbr = m.get('pbrMetallicRoughness', {})
        ex = m.get('extras') or {}
        water = ex.get('lp_water')
        paths = ['', '', '']
        flags = 1 if m.get('doubleSided') else 0
        em, tint, window = [1.0, 1.0, 1.0, 0.0], [1.0, 1.0, 1.0, 1.0], [0.0, 0.0]
        if water:
            kind = 'blend'
            flags |= WATER_FLAG
            if water.get('normal') is not None:
                paths[1] = self.images.add(np.ascontiguousarray(self.image(water['normal'])[..., :3]), 'n')
            r = float(water.get('roughness', 0.05))
            if 'impact' in water:
                # XWAT -1: the two maps replace ordinary shore foam and the constant ORM.
                paths[2] = self.images.add(self.image(water['impact']['bubbles']), 'o', alpha=True)
            else:
                paths[2] = self.images.add(np.full((4, 4, 3), (255, round(255 * r), 0), np.uint8), 'o')
            tint = [float(c) for c in water.get('color', (0.1, 0.2, 0.2))] + [float(water.get('opacity', 1.0))]
        else:
            mode = m.get('alphaMode', 'OPAQUE')
            kind = {'MASK': 'cutout', 'BLEND': 'blend'}.get(mode, 'opaque')
            fac = pbr.get('baseColorFactor', [1, 1, 1, 1])
            bt = pbr.get('baseColorTexture', {}).get('index')
            if bt is not None:
                col = self.image(bt)
                if kind == 'opaque':
                    paths[0] = self.images.add(np.ascontiguousarray(col[..., :3]), 'a')
                else:
                    rgba = col if col.shape[2] == 4 else np.dstack([col, np.full(col.shape[:2], 255, np.uint8)])
                    paths[0] = self.images.add(np.ascontiguousarray(rgba), 'a', alpha=True, coverage=kind == 'cutout')
                tint = [float(c) for c in fac]
            else:
                c = np.clip(np.round(np.array(fac[:3]) ** (1 / 2.2) * 255), 0, 255).astype(np.uint8)
                paths[0] = self.images.add(np.tile(c, (4, 4, 1)), 'a')
            nt = m.get('normalTexture', {}).get('index')
            if nt is not None:
                paths[1] = self.images.add(np.ascontiguousarray(self.image(nt)[..., :3]), 'n')
            ot = m.get('occlusionTexture', {}).get('index')
            rt = pbr.get('metallicRoughnessTexture', {}).get('index')
            rough, metal = float(pbr.get('roughnessFactor', 1.0)), float(pbr.get('metallicFactor', 1.0))
            if rt is not None or ot is not None:
                src = self.image(rt if rt is not None else ot)[..., :3].astype(np.float32)
                orm = np.empty_like(src)
                orm[..., 0] = self.image(ot)[..., 0] if ot is not None else 255.0
                orm[..., 1] = src[..., 1] * rough if rt is not None else 255.0 * rough
                orm[..., 2] = src[..., 2] * metal if rt is not None else 255.0 * metal
                if ot is not None and self.image(ot).shape[:2] != src.shape[:2]:
                    orm[..., 0] = np.asarray(Image.fromarray(self.image(ot)[..., 0]).resize(src.shape[1::-1]))
                paths[2] = self.images.add(np.clip(np.round(orm), 0, 255).astype(np.uint8), 'o')
            else:
                paths[2] = self.images.add(np.full((4, 4, 3), (255, round(255 * rough), round(255 * metal)), np.uint8), 'o')
            et = m.get('emissiveTexture', {}).get('index')
            ef = m.get('emissiveFactor', [0, 0, 0])
            if et is not None or max(ef) > 0:
                strength = float((m.get('extensions') or {}).get('KHR_materials_emissive_strength', {})
                                 .get('emissiveStrength', 1.0))
                if et is not None and kind == 'opaque':
                    kind = 'emissive'
                    paths[0] = self.images.add(np.ascontiguousarray(self.image(et)[..., :3]), 'a')
                # (the record's emissive: an sRGB colour and its intensity, as vk_scene.cpp reads it: linear rgb^2.2 x
                # intensity; glTF's factor is linear)
                em = [float(max(c, 0.0)) ** (1 / 2.2) for c in ef] + [strength]
        rec = (paths, SCENE_KIND[kind], flags, em, tint, window)
        i = len(self.recs)
        self.recs.append(rec)
        self.info.append({'index': i, 'name': name, 'mesh': name, 'kind': 'water' if water else kind, 'images': paths})
        if water:
            # (lp_water's 'xwat': the record's fields by name over WATER_XWAT, e.g. a calm pond's normal strength)
            xw = list(WATER_XWAT)
            for k, v in (water.get('xwat') or {}).items():
                xw[WATER_XWAT_NAMES.index(k)] = float(v)
            detail = b''
            if 'impact' in water:
                field = self.impact_field(water['impact']['field'])
                detail = self.images.add(field, 'o', alpha=True).encode('ascii')
                if len(detail) >= 64:
                    raise ValueError('Water field path exceeds XWAT capacity')
                xw[5], xw[7] = max(r, 0.02), -1.0
            self.water.append((i, tuple(xw), detail))
        self.index[mi] = i
        return i


class Scene:
    def __init__(self, doc, upm, mats):
        self.doc, self.upm, self.mats = doc, upm, mats
        self.V, self.I, self.meshes, self.lods, self.parts, self.inst = [], [], [], [], [], []
        self.nv = self.ni = 0
        self.mesh_index = {}
        self.tris = 0

    def lod_parts(self, gm):
        """one LOD's parts: (pos game units, nrm, uv, tris, scene material), mesh-local Quake axes"""
        out = []
        prims = [p for p in self.doc.doc['meshes'][gm]['primitives'] if p.get('mode', 4) == 4]
        for (pos, nrm, uv, tris, _), raw in zip(self.doc.primitives(gm), prims):
            if not len(tris):
                continue
            out.append((lp.gltf_to_q3(pos, self.upm), None if nrm is None else nrm @ P.T, uv, tris,
                        self.mats.get(raw.get('material'))))
        return out

    def mesh(self, gm):
        if gm in self.mesh_index:
            return self.mesh_index[gm]
        ex = self.doc.doc['meshes'][gm].get('extras') or {}
        chain = [gm] + list(ex.get('lp_lods', []))
        screens = ex.get('lp_lod_screen') or lod_screens(len(chain))
        lo, hi = np.full(3, np.inf), np.full(3, -np.inf)
        first_lod = len(self.lods)
        for k, (g, sc) in enumerate(zip(chain, screens)):
            first_part = len(self.parts)
            for pos, nrm, uv, tris, mat in self.lod_parts(g):
                n, t = vertex_frame(pos, nrm, uv, tris)
                v = np.zeros(len(pos), SCENE_VERT)
                v['pos'] = pos
                v['nrm'][:, :3] = snorm8(n)
                v['tan'] = snorm8(t)
                v['uv'] = uv if uv is not None else 0.0
                self.V.append(v)
                self.I.append(tris.astype('<u4').ravel())
                self.parts.append((self.ni, tris.size, self.nv, mat))
                self.nv += len(pos)
                self.ni += tris.size
                if k == 0:
                    self.tris += len(tris)
                lo, hi = np.minimum(lo, pos.min(0)), np.maximum(hi, pos.max(0))
            self.lods.append((first_part, len(self.parts) - first_part, float(sc)))
        if not np.isfinite(lo).all():
            del self.lods[first_lod:]
            self.mesh_index[gm] = None
            return None
        c = (lo + hi) / 2
        self.meshes.append((c, float(np.linalg.norm(hi - lo)) / 2, first_lod, len(self.lods) - first_lod))
        self.mesh_index[gm] = len(self.meshes) - 1
        return self.mesh_index[gm]

    def place(self, mi, m):
        """m: the node's glTF world matrix (metres); the instance maps mesh-local game units to world game units"""
        W = np.zeros((3, 4))
        W[:, :3] = P @ m[:3, :3] @ P.T
        W[:, 3] = lp.gltf_to_q3(m[:3, 3], self.upm)
        self.inst.append((W.astype(np.float32), mi, 0))


def lights(doc, upm):
    """KHR_lights_punctual point and spot lights -> scene light records (levelport.md, the .xscn lights section)"""
    defs = (doc.doc.get('extensions') or {}).get('KHR_lights_punctual', {}).get('lights', [])
    out = []
    for i, nd, m, chain in doc.walk():
        li = ((nd.get('extensions') or {}).get('KHR_lights_punctual') or {}).get('light')
        if li is None:
            continue
        L = defs[li]
        if L.get('type') not in ('point', 'spot'):
            continue
        org = lp.gltf_to_q3(m[:3, 3], upm)
        rng = float(L.get('range') or 20.0) * upm
        col = [float(c) for c in L.get('color', (1, 1, 1))]
        power = float(L.get('intensity', 1.0))
        d = P @ (m[:3, :3] @ np.array([0, 0, -1.0]))
        d /= max(np.linalg.norm(d), 1e-9)
        ty, co, ci = 0.0, -1.0, -1.0
        if L['type'] == 'spot':
            sp = L.get('spot', {})
            co, ci = math.cos(sp.get('outerConeAngle', math.pi / 4)), math.cos(sp.get('innerConeAngle', 0.0))
            ty = 1.0     # bit 0: a spot
        ex = nd.get('extras') or {}
        if ex.get('lp_shadow'):
            ty = float(int(ty) | 4)  # bit 2: casts shadows (a static shadow map baked at load)
        out.append((org, rng, col, power, d, co, ci, ty, None, float(ex.get('lp_haze', 1.0))))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('glb')
    ap.add_argument('map')
    ap.add_argument('--out', required=True)
    ap.add_argument('--env', help='a .xenv file packed as maps/<map>.xenv')
    ap.add_argument('--cache', help='DDS cache folder (default <out>/dds-cache)')
    ap.add_argument('--max-texture', type=int, default=4096, help='largest side of a scene image')
    a = ap.parse_args()
    t0 = time.time()
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    doc = gltfio.Document(a.glb)
    meta = doc.doc.get('asset', {}).get('extras', {}).get('levelport', {})
    upm = float(meta.get('units_per_metre', lp.UNITS_PER_METRE))
    images = SceneImages(a.map, a.cache or out / 'dds-cache')
    mats = Materials(doc, images, a.max_texture)
    sc = Scene(doc, upm, mats)

    lod_only = set()
    for mesh in doc.doc.get('meshes', []):
        lod_only.update((mesh.get('extras') or {}).get('lp_lods', []))
    placed = skipped = 0
    for i, nd, m, chain in doc.walk():
        if 'mesh' not in nd:
            continue
        if any((doc.nodes[c].get('extras') or {}).get('lp') == lp.ROLE_IGNORE for c in chain + (i,)):
            continue
        role = (nd.get('extras') or {}).get('lp', lp.ROLE_RENDER)
        if role != lp.ROLE_RENDER or nd['mesh'] in lod_only:
            skipped += 1
            continue
        mi = sc.mesh(nd['mesh'])
        if mi is not None:
            sc.place(mi, m)
            placed += 1
    lrecs = lights(doc, upm)
    print('scene: %d meshes, %d instances, %d lights, %d materials (%.0f s)' % (
        len(sc.meshes), placed, len(lrecs), len(mats.recs), time.time() - t0), flush=True)

    V = np.concatenate(sc.V) if sc.V else np.zeros(0, SCENE_VERT)
    I = np.concatenate(sc.I) if sc.I else np.zeros(0, '<u4')
    blob = xscn_blob(V, I, sc.meshes, sc.lods, sc.parts, mats.recs, sc.inst, lrecs)
    new = images.flush()
    print('scene: %d images (%d encoded) (%.0f s)' % (len(images.todo), new, time.time() - t0), flush=True)
    pk3 = out / ('zz_%s_scene.pk3' % a.map)
    with pk3write.writing(str(pk3)) as z:
        z.writestr('maps/%s.xscn' % a.map, blob, compress_type=zipfile.ZIP_DEFLATED, compresslevel=1)
        if mats.water:
            xw = struct.pack('<4sIII', b'XWAT', 1, len(mats.water), 0)
            for wi, fields, detail in mats.water:
                xw += struct.pack('<I9f64s', wi, *fields, detail)
            z.writestr('maps/%s.xwat' % a.map, xw)
        if a.env:
            z.writestr('maps/%s.xenv' % a.map, Path(a.env).read_bytes())
        images.write(z)
    rec = {'map': a.map, 'glb': str(a.glb), 'units_per_metre': upm, 'meshes': len(sc.meshes), 'lods': len(sc.lods),
           'instances': placed, 'not_render_nodes': skipped, 'vertices': int(len(V)), 'triangles_lod0': sc.tris,
           'lights': len(lrecs), 'materials': len(mats.recs), 'images': len(images.todo), 'xscn_bytes': len(blob),
           'pk3': pk3.name, 'pk3_bytes': pk3.stat().st_size, 'seconds': round(time.time() - t0)}
    (out / 'scene.json').write_text(json.dumps(rec, indent=1), encoding='utf-8')
    (out / 'materials.json').write_text(json.dumps(mats.info, indent=1), encoding='utf-8')
    print('GLTF_SCENE ' + json.dumps(rec), flush=True)


if __name__ == '__main__':
    main()
