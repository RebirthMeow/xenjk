"""Build a JKA saber hilt pack from an FF7R weapon extraction (glTF + textures).

The weapon becomes one rigid Ghoul2 model (`*default` skeleton, like the stock hilts): the blade runs along +Z from
the grip at the origin, and a `*blade1` tag sits where the weapon's own trail starts (C_TrailA_a). Each --variant writes
its own model scaled to the given blade length, with a .sab whose saberLength is that blade, no glowing blade and no
saber hum.

    python tools/characters/build_ff7r_hilt.py --src <weapon folder> --name buster --out <pk3> \
        --variant buster:true --variant buster_small:40

A variant is <saber name>:<blade length in game units, or 'true' for the FF7R character scale (38.57 u/m, Cloud's
installed model / his glTF)>.
"""
import argparse, base64, io, json, os, struct, sys, zipfile
import numpy as np
from PIL import Image

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'cloth', 'pipeline', 'model'))
import jka  # noqa: E402

UNITS_PER_M = 72.2086 / 1.87236   # installed ff7r cloud model height / source glTF height
MAX_VERTS = 999
TEX_MAX = 2048


def gltf_arrays(path):
    g = json.load(open(path))
    bins = []
    for b in g['buffers']:
        uri = b['uri']
        bins.append(base64.b64decode(uri.split(',', 1)[1]) if uri.startswith('data:')
                    else open(os.path.join(os.path.dirname(path), uri), 'rb').read())
    ncomp = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}
    dt = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}

    def acc(i):
        a = g['accessors'][i]; bv = g['bufferViews'][a['bufferView']]
        n = ncomp[a['type']]; t = np.dtype(dt[a['componentType']])
        off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
        stride = bv.get('byteStride', n * t.itemsize)
        raw = np.frombuffer(bins[bv['buffer']], np.uint8, count=stride * (a['count'] - 1) + n * t.itemsize, offset=off)
        out = np.lib.stride_tricks.as_strided(raw, (a['count'], n * t.itemsize), (stride, 1)).copy()
        return out.view(t).reshape(a['count'], n)

    prims = []
    for m in g['meshes']:
        for p in m['primitives']:
            at = p['attributes']
            prims.append(dict(pos=acc(at['POSITION']).astype(np.float64), nrm=acc(at['NORMAL']).astype(np.float64),
                              uv=acc(at['TEXCOORD_0']).astype(np.float64), idx=acc(p['indices']).reshape(-1, 3).astype(np.int64),
                              mat=g['materials'][p['material']]['name']))
    nodes = {n['name']: n for n in g['nodes']}
    return prims, nodes


def to_glm(v):
    """glTF weapon frame (blade +X, edge across Y, flat Z) -> hilt frame (blade +Z); a cyclic swap, so no mirror"""
    return np.stack([v[:, 1], v[:, 2], v[:, 0]], 1)


def surfaces_for(prim, shader, scale, prefix):
    P = to_glm(prim['pos']) * scale
    N = to_glm(prim['nrm']); N /= np.linalg.norm(N, axis=1, keepdims=True).clip(1e-9)
    tris = prim['idx']
    # chunk by blade position so each surface stays a compact piece
    order = np.argsort(P[tris].mean(1)[:, 2], kind='stable')
    out, cur, remap = [], [], {}

    def flush():
        if not cur:
            return
        inv = sorted(remap, key=remap.get)
        verts = [dict(co=tuple(map(float, P[i])), n=tuple(map(float, N[i])),
                      uv=(float(prim['uv'][i, 0]), float(prim['uv'][i, 1])), w=[1.0], b=[0]) for i in inv]
        out.append(dict(name='%s%d' % (prefix, len(out)), flags=0, shader=shader, parent=0,
                        verts=verts, tris=[(c, b, a) for a, b, c in cur], brefs=[0]))
    for t in order:
        tri = tris[t]
        new = sum(1 for i in tri if int(i) not in remap)
        if len(remap) + new > MAX_VERTS:
            flush(); cur, remap = [], {}
        cur.append(tuple(remap.setdefault(int(i), len(remap)) for i in tri))
    flush()
    return out


def tex(path, mode='RGB'):
    im = Image.open(path).convert(mode)
    if max(im.size) > TEX_MAX:
        im = im.resize((min(im.size[0], TEX_MAX), min(im.size[1], TEX_MAX)), Image.LANCZOS)
    return im


def normal_gl(path):
    a = np.asarray(tex(path), np.float32) / 127.5 - 1.0
    x, y = a[..., 0], -a[..., 1]                      # FF7R _N maps are DirectX two-channel
    z = np.sqrt(np.clip(1.0 - x * x - y * y, 0.0, 1.0))
    return Image.fromarray(np.clip((np.stack([x, y, z], -1) + 1.0) * 127.5, 0, 255).astype(np.uint8))


def jpg(im, q=95):
    b = io.BytesIO(); im.save(b, 'JPEG', quality=q); return b.getvalue()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--src', required=True, help='weapon folder with Model/*.gltf and Texture/*_C,_N,_Mr,_Mg pngs')
    ap.add_argument('--name', required=True, help='texture/shader folder name under models/weapons2/')
    ap.add_argument('--out', required=True)
    ap.add_argument('--variant', action='append', required=True)
    ap.add_argument('--label', default=None, help='menu label prefix (default: --name)')
    a = ap.parse_args()

    gltf = next(os.path.join(a.src, 'Model', f) for f in os.listdir(os.path.join(a.src, 'Model')) if f.endswith('.gltf'))
    prims, nodes = gltf_arrays(gltf)
    trail0 = float(nodes['C_TrailA_a']['translation'][0])
    # the blade runs from the trail start to the weapon's tip (C_Body_End); a curved blade's trail is a chain
    # (Masamune: C_TrailA_a..d), so the second marker is not the end
    trail_len = float(nodes['C_Body_End']['translation'][0]) - trail0
    T = {k[-2:].lstrip('_'): os.path.join(a.src, 'Texture', f) for f in os.listdir(os.path.join(a.src, 'Texture'))
         for k in [f[:-4]]}
    base = 'models/weapons2/%s/' % a.name
    z = zipfile.ZipFile(a.out, 'w', zipfile.ZIP_DEFLATED)

    # textures + shaders (shared by every variant)
    body = base + 'body'
    z.writestr(body + '.jpg', jpg(tex(T['C'])))
    z.writestr(body + '_n.jpg', jpg(normal_gl(T['N'])))
    size = tex(T['C']).size
    orm = Image.merge('RGB', [Image.new('L', size, 255), tex(T['Mg'], 'L').resize(size), tex(T['Mr'], 'L').resize(size)])
    z.writestr(body + '_orm.jpg', jpg(orm))
    materia = base + 'materia'
    z.writestr(materia + '.jpg', jpg(Image.new('RGB', (8, 8), (40, 190, 90))))
    z.writestr(materia + '_orm.jpg', jpg(Image.new('RGB', (8, 8), (255, 40, 0))))
    shader = ''
    shader += '%s\n{\n\t{\n\t\tmap %s\n\t\tnormalMap %s_n\n\t\tormMap %s_orm\n\t\trgbGen lightingDiffuse\n\t}\n}\n\n' % (
        body, body, body, body)
    shader += '%s\n{\n\t{\n\t\tmap %s\n\t\tormMap %s_orm\n\t\trgbGen lightingDiffuse\n\t}\n' \
              '\t{\n\t\tmap %s\n\t\tblendFunc GL_ONE GL_ONE\n\t\trgbGen const ( 0.25 0.25 0.25 )\n\t\tglow\n\t}\n}\n\n' % (
                  materia, materia, materia, materia)
    z.writestr('shaders/%s.mtr' % a.name, shader)
    z.writestr('shaders/%s.shader' % a.name, shader)

    sab = ''
    for var in a.variant:
        sname, length = var.split(':')
        units_per_m = UNITS_PER_M if length == 'true' else float(length) / trail_len
        blade = trail_len * units_per_m
        surfs = [dict(name='w_saber', flags=0, shader=body, parent=-1, verts=[], tris=[], brefs=[0])]
        for p in prims:
            surfs += surfaces_for(p, materia if 'Materia' in p['mat'] else body, units_per_m,
                                  'materia' if 'Materia' in p['mat'] else 'body')
        # root needs geometry for the hierarchy: give it the first chunk's content and drop that chunk
        first = surfs.pop(1); first.update(name='w_saber', parent=-1); surfs[0] = first
        # the stock hilt's tag triangle (saber_1.glm), moved to the trail start on the axis
        t0 = np.array([0.0, 0.0, trail0 * units_per_m])
        tag = [t0, t0 + (2.0, 0.04, 1.0), t0 + (0.0, 0.01, 1.0)]
        surfs.append(dict(name='*blade1', flags=1, shader='[NoMaterial]', parent=0,
                          verts=[dict(co=tuple(map(float, c)), n=(0.0, 0.0, 1.0), uv=(0.0, 0.0), w=[1.0], b=[0]) for c in tag],
                          tris=[(0, 1, 2)], brefs=[0]))
        mpath = base + '%s.glm' % sname
        tmp = a.out + '.%s.glm' % sname
        jka.write_glm(tmp, mpath[:-4], '*default', 1, surfs)
        z.write(tmp, mpath); os.remove(tmp)
        allp = np.concatenate([np.array([v['co'] for v in s['verts']]) for s in surfs if s['verts']])
        print('%s: %d u/m, blade %.1f u, model z %.1f..%.1f, %d surfaces' % (
            sname, units_per_m, blade, allp[:, 2].min(), allp[:, 2].max(), len(surfs)))
        label = (a.label or a.name) + ('' if len(a.variant) == 1 else ' (true size)' if length == 'true' else ' (saber reach)')
        sab += ('%s\n{\n\tname\t\t"%s"\n\tsaberType\tSABER_SINGLE\n\tsaberModel\t"%s"\n'
                '\tsoundOn\t\t"sound/weapons/saber/saberon.wav"\n\tsoundLoop\t"sound/null.wav"\n'
                '\tsoundOff\t"sound/weapons/saber/saberoff.wav"\n\tsaberLength\t%.1f\n\tsaberColor\twhite\n'
                '\tnoBlade\t\t1\n\tnoDlight\t1\n\ttrailStyle\t1\n}\n\n') % (sname, label, mpath, blade)
    z.writestr('ext_data/sabers/%s.sab' % a.name, sab)
    z.close()
    print('wrote', a.out)


if __name__ == '__main__':
    main()
