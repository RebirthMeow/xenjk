"""rt_waterfall_scans.py -- the waterfall garden's scanned CC0 material sets (docs/renderer-raytracing.md 11.18): turns
downloaded Poly Haven texture sets (2k jpg: diff.jpg, nor_gl.jpg, rough.jpg per asset folder) into rt_waterfall.py's
WF_ASSETS folder (<out>/<material>/albedo.png, normal.png (OpenGL), rough.png).

    python -I tools/levelport/rt_waterfall_scans.py <cc0 dir> <assets out>
    WF_ASSETS=<assets out> WF_CLIFF_UV=192 WF_ROCK_TILE=120 python tools/levelport/rt_waterfall.py --out <dir>

Plainly tiling materials take a scan as it is (resized, toned). The rock and stepping-stone bodies keep the generator's
zone layout (rt_waterfall_art.rock_zones / step_zones: moss top, dry stone, algae line, wet base): the scan is the
stone, and the generated masks lay the moss, algae and wetness over it.
"""
import io
import sys
from pathlib import Path

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parent))
import rt_waterfall_art as A  # noqa: E402

SIZE = 1024
# material -> (asset, tone): tone = (saturation, brightness, wet darkening 0..1)
PLAIN = {
    'wf_cliff': ('rock_face_03', (0.45, 0.92, 0.0)),
    'wf_cliff_wet': ('rock_face_03', (0.4, 0.92, 1.0)),
    'wf_shore': ('ganges_river_pebbles', (0.85, 1.0, 0.75)),
    'wf_pondbed': ('river_small_rocks', (0.7, 0.85, 1.0)),
    'wf_bark': ('trident_maple_bark', (0.9, 1.05, 0.0)),
    'wf_bark_pine': ('pine_bark', (0.7, 0.95, 0.0)),
    'wf_step_top': ('rock_boulder_dry', (0.6, 0.92, 0.0)),
}
ZONES = {'wf_rock': ('mossy_rock', 51, 'rock'), 'wf_rock_warm': ('lichen_rock', 57, 'rock'),
         'wf_rock_step': ('rock_boulder_dry', 61, 'step')}


def load(d, name, mode='RGB'):
    im = Image.open(d / name).convert(mode).resize((SIZE, SIZE), Image.LANCZOS)
    return np.asarray(im, np.float64)


def tone(col, sat, bright, wet):
    g = col.mean(-1, keepdims=True)
    col = (g + (col - g) * sat) * bright
    if wet:
        col = A.lerp(col, col * 0.45 + np.array([3.0, 7.0, 5.0]), wet)
    return col


def save(out, name, col, nrm, rough):
    d = out / name
    d.mkdir(parents=True, exist_ok=True)
    Image.fromarray(np.clip(np.round(col), 0, 255).astype(np.uint8)).save(d / 'albedo.png')
    Image.fromarray(np.clip(np.round(nrm), 0, 255).astype(np.uint8)).save(d / 'normal.png')
    Image.fromarray(np.clip(np.round(rough * 255), 0, 255).astype(np.uint8)).save(d / 'rough.png')


def nrm_vec(n8):
    v = n8 / 127.5 - 1.0
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-6)


def main():
    src, out = Path(sys.argv[1]), Path(sys.argv[2])
    for mat, (aid, (sat, bright, wet)) in PLAIN.items():
        d = src / aid
        col = tone(load(d, 'diff.jpg'), sat, bright, wet)
        rough = load(d, 'rough.jpg', 'L') / 255.0
        if wet:
            rough = A.lerp(rough, 0.18 + 0.15 * rough, wet)
        save(out, mat, col, load(d, 'nor_gl.jpg'), rough)
        print(mat, '<-', aid)
    for mat, (aid, seed, kind) in ZONES.items():
        d = src / aid
        proc = A.rock_zones(SIZE, seed) if kind == 'rock' else A.step_zones(SIZE, seed)
        if mat == 'wf_rock_warm':
            proc = A.rock_zones(SIZE, seed, tint=(116, 104, 90), lichen=0.35)
        m = proc.masks
        stone = tone(load(d, 'diff.jpg'), 0.8, 1.0, 0.0)
        srough = load(d, 'rough.jpg', 'L') / 255.0
        snrm = nrm_vec(load(d, 'nor_gl.jpg'))
        # the generated set's own normal (from its height) for the moss
        pn = nrm_vec(np.asarray(Image.open(io.BytesIO(A.normal_png(proc.height, proc.strength))).convert('RGB'), np.float64))
        cover = m['cover']
        col = A.lerp(stone, m['moss'], cover)
        col = A.lerp(col, col * 0.42 + A.C(4, 8, 4), m['wet'])
        col = A.lerp(col, A.C(42, 50, 24), 0.55 * m['algae'])
        if 'ring' in m:
            col = A.lerp(col, A.C(58, 78, 28), 0.8 * m['ring'])
        rough = A.lerp(srough, 0.95, cover)
        rough = A.lerp(rough, 0.2 + 0.12 * srough, m['wet'])
        n = A.lerp(snrm, pn, cover)
        n = n / np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-6)
        save(out, mat, col, (n + 1) * 127.5, rough)
        print(mat, '<-', aid, '(zones)')


if __name__ == '__main__':
    main()
