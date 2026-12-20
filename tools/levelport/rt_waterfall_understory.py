"""Optional CC0 Poly Haven forest details (Fern 02, https://polyhaven.com/a/fern_02).

WF_UNDERSTORY points at the folder containing the fern_02 2K glTF download.
Only the mesh primitives are used, not gallery layout.
"""
import json
import math
from pathlib import Path

import numpy as np
from PIL import Image

import rt_waterfall_art as A


def _read(folder, name):
    path = Path(folder) / name
    doc = json.loads((path / (name + '_2k.gltf')).read_text(encoding='utf8'))
    buf = (path / (name + '.bin')).read_bytes()

    def attr(idx):
        a = doc['accessors'][idx]
        v = doc['bufferViews'][a['bufferView']]
        dtype = {5123: '<u2', 5125: '<u4', 5126: '<f4'}[a['componentType']]
        dim = {'VEC2': 2, 'VEC3': 3, 'SCALAR': 1}[a['type']]
        step = np.dtype(dtype).itemsize
        return np.ndarray((a['count'], dim), dtype=dtype, buffer=buf,
                          offset=v.get('byteOffset', 0) + a.get('byteOffset', 0),
                          strides=(v.get('byteStride', step*dim), step))

    for m in doc['meshes']:
        prim, = m['primitives']
        p, n, uv = [attr(prim['attributes'][a]) for a in ('POSITION', 'NORMAL', 'TEXCOORD_0')]
        # Y up to Z up. Preserve the original UV islands and tangent space.
        yield (p[:, [0, 2, 1]] * (1, -1, 1), n[:, [0, 2, 1]] * (1, -1, 1),
               uv, attr(prim['indices']).reshape(-1, 3))


def _maps(folder, name):
    def read(suffix):
        path = Path(folder) / name / 'textures' / f'{name}_{suffix}_2k.jpg'
        with Image.open(path) as im:
            return np.asarray(im.convert('RGB').resize((1024, 1024), Image.Resampling.LANCZOS))

    arm = read('arm') / 255.
    diffuse = read('diff') * (.50 + .50*arm[:, :, :1])
    return A.TexSet(diffuse, A.png(read('nor_gl')), rough=arm[:, :, 1])


def understory(folder, add, M, ground_z):
    def plant(mat, g, x, y, size, yaw, depth):
        c, s = math.cos(yaw), math.sin(yaw)
        rot = np.array([[c, s, 0], [-s, c, 0], [0, 0, 1]])
        p, n, uv, t = g
        pos = (p @ rot)*size + (x, y, float(ground_z(x, y))-depth)
        add(mat, A.mesh(pos, n @ rot, uv, t), 'bank_%d_%d' % (x//240, y//240))

    frond = M.pbr('wf_bracken', 'fern_02_1k', lambda: _maps(folder, 'fern_02'), double_sided=True)
    ferns = list(_read(folder, 'fern_02'))
    rng = np.random.default_rng(308)
    for x, y, span in [(-253,-337,51), (-57,-314,45), (-307,-212,64), (227,-256,58),
                       (-433,46,64), (-419,189,55), (441,46,54), (443,192,48),
                       (-417,-144,58), (360,-171,64), (297,-478,56), (-463,-510,52),
                       (-275,-481,58), (-76,-508,53), (-290,-688,64), (73,-655,67)]:
        for j, (dx, dy) in enumerate(((0,0), (-23,14), (21,-10))):
            plant(frond, ferns[(int(rng.integers(2))+2*(j>0))], x+dx, y+dy,
                  span*rng.uniform(.92, 1.2), rng.uniform(0, math.tau), .9)
