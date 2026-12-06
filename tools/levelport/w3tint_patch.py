"""Re-encode a built Witcher 3 scene's terrain tint images as BC7, as a small override pack (no scene rebuild).

The tints went in as BC1 (w3scene.py before 2026-11-28): BC1's 5:6:5 endpoints tilt a near-grey tint green or magenta
by a few levels a 4x4 block, and under the tint's overlay that is a 2-3 % colour step along every tile border, where
the two tiles' edge texels no longer agree (their sources share the border column exactly). BC7 holds them.

Reads maps/<map>.xw3t from the scene packs, maps each tile's tint image to its source PNG through the material name
(terrain_tile_<key>) and the work folder's terrain/tiles.json (terrain_far/tiles.json for the far ring), checks the
image path is the one w3scene.py named from those pixels (its content hash), and writes the BC7 DDS under the same
path into the output pack. Name it to outrank the scene packs: zz_<map>_scene_tint.pk3 sorts after
zz_<map>_scene3.pk3 (pack order compares names uppercased: '_' is above the digits and letters).

  python tools/levelport/w3tint_patch.py <scene build dir> <work dir> <out.pk3> [--map w3_city]
"""
import argparse
import hashlib
import json
import struct
import sys
import zipfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from xscn import dds_bytes  # noqa: E402


def xw3t_tints(blob):
    """[(material index, tint image path)] of an .xw3t"""
    magic, ver, nt, nl = struct.unpack_from('<4s3I', blob, 0)
    assert magic == b'XW3T' and ver in (1, 2), (magic, ver)
    o = 16 + 4 * (8 if ver == 2 else 4) * nl + 64 * 2 * nl
    out = []
    for _ in range(nt):
        tm, m = struct.unpack_from('<2I', blob, o)
        out.append((tm, blob[o + 16:o + 80].rstrip(b'\0').decode('ascii')))
        o += 80 + 2 * m * m
    return out


def source_tint(props):
    """The tile's tint as w3scene.py added it (RGBA read, flipped to the tile's -y edge first, RGB), or None"""
    from PIL import Image
    png = (props.get('witcher_terrain_texture_buffer') or '') + '.detail_v5_tint.png'
    if not Path(png).is_file():
        return None
    im = Image.open(png)
    im.load()
    return np.ascontiguousarray(np.asarray(im.convert('RGBA'))[::-1, :, :3])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('build', help='the scene build folder (zz_<map>_scene*.pk3, materials.json)')
    ap.add_argument('work', help='the work folder the scene was built from (terrain/, terrain_far/)')
    ap.add_argument('out', help='the override pack to write')
    ap.add_argument('--map', default='w3_city')
    a = ap.parse_args()
    build, work = Path(a.build), Path(a.work)
    packs = [zipfile.ZipFile(p) for p in sorted(build.glob('zz_%s_scene*.pk3' % a.map))]
    blob = next(z.read(n) for z in packs for n in z.namelist() if n == 'maps/%s.xw3t' % a.map)
    tiles = xw3t_tints(blob)
    key_of = {e['index']: e['name'][len('terrain_tile_'):] for e in json.load(open(build / 'materials.json', encoding='utf-8'))
              if e['name'].startswith('terrain_tile_')}
    props = {}
    for sub in ('terrain_far', 'terrain'):      # (the near tiles win, as w3scene.py takes them)
        tj = work / sub / 'tiles.json'
        if tj.exists():
            props.update({k: r['props'] for k, r in json.load(open(tj, encoding='utf-8'))['tiles'].items()})

    def one(item):
        tm, path = item
        if not path:
            return path, None, 'no tint'
        p = props.get(key_of.get(tm))
        img = source_tint(p) if p else None
        if img is None:
            return path, None, 'no source'
        key = hashlib.sha1(img.tobytes() + repr((img.shape, 'a', False)).encode()).hexdigest()[:16]
        if not path.endswith('/%sa.dds' % key):
            return path, None, 'hash differs (not the image the scene was built from)'
        return path, dds_bytes(img, True), 'ok'

    with ThreadPoolExecutor() as ex:
        res = list(ex.map(one, tiles))
    counts = {}
    for _, _, why in res:
        counts[why] = counts.get(why, 0) + 1
    with zipfile.ZipFile(a.out, 'w') as z:
        for path, dds, why in sorted(res):
            if dds is not None:
                z.writestr(zipfile.ZipInfo(path), dds, compress_type=zipfile.ZIP_STORED)
    print('w3tint_patch: %d tiles; %s -> %s' % (len(tiles), ', '.join('%s %d' % kv for kv in sorted(counts.items())), a.out))
    return 0 if counts.get('ok') else 1


if __name__ == '__main__':
    sys.exit(main())
