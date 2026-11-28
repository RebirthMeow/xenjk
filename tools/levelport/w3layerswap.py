"""w3layerswap.py -- a finished Witcher 3 work folder with some layers taken out and a stage's layers put in, as a new
work folder beside it (Beauclair: the q704 banquet dressing in, the market dressing the game hides for it out).

Plain Python. The base is a work folder every later step has run on (w3city, cloth, trees, autohide, entfill...); the
stage is a work folder of the layers to add, made the same way (w3city.py from the dump with only those layers, then
the same steps on it: w3flags + w3merge for cloth, w3enttmpl + w3entfill, w3autohide). The new folder gets:

- placements.json: the base's placements, lights and fx but those whose layer matches a --remove pattern, then the
  stage's; a stage SpeedTree placement (kind 'srt') whose tree the base already turned into a mesh (w3trees.py: the
  index record kind 'srt' with its glb) becomes kind 'w2mesh' with the record's materials as slots, as w3trees.py
  writes them (a tree the base lacks is refused: run w3trees.py on the stage first);
- materials.json, meshes/index.json: the base's records, then the stage's names the base lacks (the base's kept);
- meshes/*.glb: hard links to the base's and the stage's files (a copy where the drive refuses a link);
- autohide.json: the base's, the stage's mesh values added and its layers' sector and component rows;
- collision.json: the base's shapes but the removed layers', then the stage's;
- every other file and folder of the base (terrain, terrain_far, srt_images, srt_tops, scene_dds, water_shapes.json,
  terrain_cuts.json, trees.json, the build record...): hard links, file by file (w3scene writes its image cache by
  new names through a temporary file and a rename, so a linked cache is never written through). The base's
  *.pre-*.json step copies and baselines.json are left out: the new folder is a fresh export (w3work.new_export).

Nothing in the base or the stage is written.

    python tools/levelport/w3layerswap.py --base WORK --stage STAGE --out NEW [--remove REGEX ...] [--report out.json]
"""
import argparse
import json
import os
import re
import shutil
import sys
from collections import Counter
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import w3work  # noqa: E402

WRITTEN = {'placements.json', 'materials.json', 'collision.json', 'autohide.json', 'city.json', 'baselines.json'}
STEP_COPY = re.compile(r'\.pre-[^/\\]+\.json$|\.(wind-update|partial)\.json$|\.partial$')


def link(src, dst, n):
    try:
        os.link(src, dst)
        n['linked'] += 1
    except OSError:
        shutil.copy2(src, dst)
        n['copied'] += 1


def link_tree(src, dst, n, skip=()):
    for root, dirs, files in os.walk(src):
        rel = os.path.relpath(root, src)
        dirs[:] = [d for d in dirs if not (rel == '.' and d in skip)]
        (dst / rel).mkdir(parents=True, exist_ok=True)
        for f in files:
            if rel == '.' and (f in WRITTEN or STEP_COPY.search(f)):
                continue
            link(Path(root) / f, dst / rel / f, n)


def dump(path, data):
    tmp = path.with_name(path.name + '.partial')
    with open(tmp, 'w', encoding='utf-8') as fp:
        json.dump(data, fp)
    os.replace(tmp, path)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--base', required=True, type=Path)
    ap.add_argument('--stage', required=True, type=Path)
    ap.add_argument('--out', required=True, type=Path)
    ap.add_argument('--remove', nargs='*', default=[], help='layer patterns (regular expressions) taken out of the base')
    ap.add_argument('--report', type=Path)
    a = ap.parse_args()
    base, stage, out = a.base, a.stage, a.out
    if out.exists() and any(out.iterdir()):
        sys.exit('w3layerswap: %s exists and is not empty' % out)
    rx = [re.compile(r, re.I) for r in a.remove]

    def removed(layer):
        return bool(layer) and any(r.search(layer) for r in rx)
    rep = {'base': str(base), 'stage': str(stage), 'remove': a.remove, 'files': Counter(), 'removed': {}, 'added': {}}
    out.mkdir(parents=True, exist_ok=True)
    # every base file but the ones written here and the step copies; meshes/index.json is written below
    link_tree(base, out, rep['files'], skip=('stale-baselines',))
    (out / 'meshes' / 'index.json').unlink()

    pl = json.load(open(base / 'placements.json', encoding='utf-8'))
    sp = json.load(open(stage / 'placements.json', encoding='utf-8'))
    index = json.load(open(base / 'meshes' / 'index.json', encoding='utf-8'))
    s_index = json.load(open(stage / 'meshes' / 'index.json', encoding='utf-8'))
    srt_refused = Counter()
    for key in ('placements', 'lights', 'fx'):
        keep = [x for x in pl.get(key, []) if not removed(x.get('layer'))]
        rep['removed'][key] = Counter(x.get('layer') for x in pl.get(key, []) if removed(x.get('layer')))
        add = []
        for x in sp.get(key, []):
            if key == 'placements' and x.get('kind') == 'srt':
                rec = index.get(x['mesh'])
                if not rec or rec.get('kind') != 'srt' or not rec.get('file'):
                    srt_refused[x['mesh']] += 1
                    continue
                x = dict(x, kind='w2mesh', slots=list(rec['materials']), srt_source=True)
                x['expected_materials'] = len(x['slots'])
                rep['files']['srt_converted'] += 1
            add.append(x)
        rep['added'][key] = Counter(x.get('layer') for x in add)
        pl[key] = keep + add
    if srt_refused:
        sys.exit('w3layerswap: SpeedTree placements whose tree the base has no mesh for (run w3trees.py on the '
                 'stage): %s' % dict(srt_refused))
    for k, v in (sp.get('skipped') or {}).items():
        pl.setdefault('skipped', {})[k] = pl.get('skipped', {}).get(k, 0) + v

    mats = json.load(open(base / 'materials.json', encoding='utf-8'))
    n_mat = 0
    for name, rec in json.load(open(stage / 'materials.json', encoding='utf-8')).items():
        if name not in mats:
            mats[name] = rec
            n_mat += 1
    rep['materials_added'] = n_mat
    n_mesh = 0
    for key, rec in s_index.items():
        if key in index:
            continue
        index[key] = rec
        dst = out / 'meshes' / rec['file']
        if not dst.exists():
            link(stage / 'meshes' / rec['file'], dst, rep['files'])
        n_mesh += 1
    rep['meshes_added'] = n_mesh

    col = json.load(open(base / 'collision.json', encoding='utf-8'))
    s_col = json.load(open(stage / 'collision.json', encoding='utf-8'))
    rep['removed']['shapes'] = Counter(s.get('layer') for s in col['shapes'] if removed(s.get('layer')))
    col['shapes'] = [s for s in col['shapes'] if not removed(s.get('layer'))] + s_col['shapes']
    rep['added']['shapes'] = Counter(s.get('layer') for s in s_col['shapes'])

    ah = None
    if (base / 'autohide.json').is_file():
        ah = json.load(open(base / 'autohide.json', encoding='utf-8'))
        if (stage / 'autohide.json').is_file():
            sa = json.load(open(stage / 'autohide.json', encoding='utf-8'))
            for m, v in sa['mesh'].items():
                ah['mesh'].setdefault(m, v)
            for part in ('sector', 'component'):
                for lay, d in sa[part].items():
                    ah[part][lay] = d
            rep['autohide_layers_added'] = sorted(set(sa['sector']) | set(sa['component']))
        else:
            rep['autohide_stage_missing'] = True

    w3work.new_export(str(out))
    dump(out / 'placements.json', pl)
    dump(out / 'materials.json', mats)
    dump(out / 'meshes' / 'index.json', index)
    dump(out / 'collision.json', col)
    if ah is not None:
        dump(out / 'autohide.json', ah)
    rep.update(placements=len(pl['placements']), lights=len(pl['lights']), fx=len(pl.get('fx', [])),
               shapes=len(col['shapes']), materials=len(mats), meshes=len(index))
    rep['files'] = dict(rep['files'])
    rep['removed'] = {k: dict(v) for k, v in rep['removed'].items()}
    rep['added'] = {k: dict(v) for k, v in rep['added'].items()}
    if a.report:
        a.report.write_text(json.dumps(rep, indent=1), encoding='utf-8')
    print('w3layerswap ->', out, json.dumps({k: v for k, v in rep.items() if k not in ('removed', 'added')}))
    print('removed', json.dumps(rep['removed']))
    print('added', json.dumps(rep['added']))


if __name__ == '__main__':
    main()
