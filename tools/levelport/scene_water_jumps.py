"""scene_water_jumps.py -- a built scene's water walls dropped: an overlay pack with the .xscn whose steep water
triangles are made degenerate.

    python tools/levelport/scene_water_jumps.py <scene.pk3> <out overlay.pk3> [--map NAME] [--min-nz 0.7] [--report J]

w3water.shape_quads gave a water shape's cells the shape's level at each corner; a cell across a level jump (Beauclair's
moat lip at 80.6 m over the gorge at 67.1 m) stood up as a wall of water: near-vertical quads that the water shader
draws as sky- and black-mirrored slabs along the falls (screenpos 20261127-232119 weirdholeinwater). w3water now leaves
those cells out (MAX_CELL_RISE); this drops them from a scene already built: every triangle of a water-material part
(materials.json kind 'water', beside the pack) whose normal z is under --min-nz gets the index triple (a, a, a). Only
the index section changes (same size); vertices, instances and the other sections stay byte for byte.

The overlay holds maps/<map>.xscn alone and is named so the engine loads it after the scene's shards (an underscore
sorts after the shards' digits: zz_<map>_scene_zwater.pk3 serves over zz_<map>_scene3.pk3), stored (the renderer streams
only stored scene files). Single-file scenes only."""
import argparse
import hashlib
import json
import sys
import zipfile
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import levelcheck  # noqa: E402
import pk3write  # noqa: E402
from xscn import SCENE_VERT  # noqa: E402


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('scene', type=Path)
    ap.add_argument('out', type=Path)
    ap.add_argument('--map', default=None)
    ap.add_argument('--min-nz', type=float, default=0.7)
    ap.add_argument('--flatten', action='store_true',
                    help="raise each steep triangle's cell (its quad's four vertices) to the cell's highest corner "
                         "instead of dropping it: the upper water runs on to the lip (vertices change, not indices)")
    ap.add_argument('--report', type=Path)
    a = ap.parse_args(argv)
    packs = levelcheck.PackSet([p for p in levelcheck.scene_packs(a.scene) if p.resolve() != a.out.resolve()])
    names = [n for n in packs.namelist() if n.endswith('.xscn') and (a.map is None or n == 'maps/%s.xscn' % a.map)]
    if len(names) != 1:
        sys.exit('scene_water_jumps: want one .xscn, found %s' % names)
    name = names[0]
    blob = bytearray(packs.read(name))
    src_sha = hashlib.sha256(blob).hexdigest()
    count, ofs = levelcheck.xscn_head(packs, name)
    dt = levelcheck.XSCN_DT
    V = np.frombuffer(blob, SCENE_VERT, count[0], ofs[0])     # a view: edits land in blob
    I = np.frombuffer(blob, '<u4', count[1], ofs[1])          # a view: edits land in blob
    meshes = np.frombuffer(blob, dt[2], count[2], ofs[2])
    lods = np.frombuffer(blob, dt[3], count[3], ofs[3])
    parts = np.frombuffer(blob, dt[4], count[4], ofs[4])
    recs = json.loads(Path(str(a.scene)).with_name('materials.json').read_text(encoding='utf-8'))
    water = [m['index'] for m in recs if m.get('kind') == 'water']
    wp = np.nonzero(np.isin(parts['mi'], water))[0]
    dropped, total = 0, 0
    for k in wp:
        p = parts[k]
        tri = I[p['fi']:p['fi'] + p['ni']].reshape(-1, 3)
        P = V['pos'][tri.astype(np.int64) + p['vo']].astype(np.float64)
        n = np.cross(P[:, 1] - P[:, 0], P[:, 2] - P[:, 0])
        ln = np.linalg.norm(n, axis=1)
        nz = np.abs(n[:, 2]) / np.where(ln > 0, ln, 1)
        bad = (ln > 0) & (nz < a.min_nz)
        total += len(tri)
        if bad.any():
            if a.flatten:
                # (w3scene writes a cell as its own 4 vertices, triangles (0 1 2) (0 2 3): a quad is local index // 4)
                for q in np.unique(tri[bad].astype(np.int64) // 4):
                    vi = p['vo'] + 4 * q + np.arange(4)
                    pos = V['pos'][vi]
                    pos[:, 2] = pos[:, 2].max()
                    V['pos'][vi] = pos
            else:
                tri[bad] = tri[bad][:, :1]
            dropped += int(bad.sum())
    out_sha = hashlib.sha256(blob).hexdigest()
    a.out.parent.mkdir(parents=True, exist_ok=True)
    # stored, not deflated: rd-vulkan streams a scene's geometry only when every scene file is stored in its pack
    with pk3write.writing(a.out, compression=zipfile.ZIP_STORED) as z:
        info = zipfile.ZipInfo(name, date_time=(2026, 11, 28, 0, 0, 0))
        info.compress_type = zipfile.ZIP_STORED
        info.file_size = len(blob)
        with z.open(info, 'w') as f:
            mv = memoryview(blob)
            for o in range(0, len(mv), 1 << 24):
                f.write(mv[o:o + (1 << 24)])
    h = hashlib.sha256()
    with open(a.out, 'rb') as f:
        for b in iter(lambda: f.read(1 << 24), b''):
            h.update(b)
    rep = {'scene': str(a.scene), 'member': name, 'water_parts': int(len(wp)), 'water_triangles': total,
           'dropped_triangles' if not a.flatten else 'flattened_triangles': dropped, 'min_nz': a.min_nz, 'xscn_sha256_in': src_sha, 'xscn_sha256_out': out_sha,
           'overlay': str(a.out), 'overlay_sha256': h.hexdigest()}
    if a.report:
        a.report.write_text(json.dumps(rep, indent=1), encoding='utf-8')
    print(json.dumps(rep, indent=1))


if __name__ == '__main__':
    main()
