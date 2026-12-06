"""scene_overlay.py -- the members of a new scene build that differ from the installed scene packs, as one overlay pack.

A rebuilt render scene (w3scene.py: zz_<map>_scene.pk3 + _scene2 + _scene3 shards) mostly repeats the installed one:
its images are named by their content, so only the changed maps/<map>.* files and the new images differ. This writes
those (a member whose name is not in the installed packs, or whose CRC or size differs) into one pack, stored
(ZIP_STORED: a deflated scene file turns the renderer's geometry streaming off). The shards are compared as one set
(their boundaries move between builds). Names another installed pack owns (--keep-out, the tint pack's replaced
images) are refused unless the new member is byte-identical to that pack's copy, so that pack keeps winning for them.

    python tools/levelport/scene_overlay.py --new <build pk3> [...] --old <installed pk3> [...] --out <overlay.pk3>
        [--keep-out <pk3> ...] [--report out.json] [--max-gb 3]

Stops without writing past --max-gb (a renumbered build would otherwise ship gigabytes) or when a member of the new
build is missing from it that the old had (reported: the overlay cannot delete)."""
import argparse
import hashlib
import json
import sys
import zipfile
from pathlib import Path


def members(paths):
    out = {}
    for p in paths:
        with zipfile.ZipFile(p) as z:
            for i in z.infolist():
                if not i.is_dir():
                    out.setdefault(i.filename.lower(), (p, i.filename, i.CRC, i.file_size))
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--new', nargs='+', required=True, type=Path)
    ap.add_argument('--old', nargs='+', required=True, type=Path)
    ap.add_argument('--keep-out', nargs='*', default=[], type=Path)
    ap.add_argument('--out', required=True, type=Path)
    ap.add_argument('--report', type=Path)
    ap.add_argument('--max-gb', type=float, default=3.0)
    a = ap.parse_args()
    new, old, keep = members(a.new), members(a.old), members(a.keep_out)
    diff, refused = [], []
    for k, (p, name, crc, size) in sorted(new.items()):
        o = old.get(k)
        if o is not None and o[2] == crc and o[3] == size:
            continue
        kk = keep.get(k)
        if kk is not None and not (kk[2] == crc and kk[3] == size):
            refused.append(name)
            continue
        diff.append((k, p, name, crc, size, 'changed' if o else 'new'))
    gone = sorted(old[k][1] for k in old if k not in new)
    total = sum(d[4] for d in diff)
    rep = {'new_members': len(new), 'old_members': len(old), 'overlay_members': len(diff),
           'overlay_bytes': total, 'changed': [d[2] for d in diff if d[5] == 'changed'],
           'new_count': sum(d[5] == 'new' for d in diff), 'refused_keep_out': refused, 'missing_from_new': gone[:200],
           'missing_from_new_count': len(gone)}
    print(json.dumps({k: v for k, v in rep.items() if k != 'missing_from_new'}, indent=1)[:3000])
    if total > a.max_gb * 1e9:
        sys.exit('scene_overlay: %.2f GB differ (over --max-gb): not written' % (total / 1e9))
    if refused:
        sys.exit('scene_overlay: %d names another pack owns differ: not written' % len(refused))
    a.out.parent.mkdir(parents=True, exist_ok=True)
    tmp = a.out.with_name(a.out.name + '.partial')
    with zipfile.ZipFile(tmp, 'w', zipfile.ZIP_STORED, allowZip64=False) as zo:
        for k, p, name, crc, size, _ in diff:
            with zipfile.ZipFile(p) as zi:
                src = zi.getinfo(name)
                info = zipfile.ZipInfo(name, date_time=src.date_time)      # (a copy: the source's info stays deflated)
                info.compress_type = zipfile.ZIP_STORED
                info.file_size = src.file_size
                with zi.open(src) as f, zo.open(info, 'w') as g:
                    while True:
                        b = f.read(1 << 24)
                        if not b:
                            break
                        g.write(b)
    tmp.replace(a.out)
    h = hashlib.sha256()
    with open(a.out, 'rb') as f:
        for b in iter(lambda: f.read(1 << 24), b''):
            h.update(b)
    rep['sha256'] = h.hexdigest()
    rep['pk3_bytes'] = a.out.stat().st_size
    if a.report:
        a.report.write_text(json.dumps(rep, indent=1), encoding='utf-8')
    print('scene_overlay ->', a.out, rep['pk3_bytes'], rep['sha256'])


if __name__ == '__main__':
    main()
