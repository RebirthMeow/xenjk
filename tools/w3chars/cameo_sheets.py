"""Pose-sheet specs for every crowd cameo: each job clip its spots play, the cameo (its new GLA) beside the townsfolk
it was retargeted from, at the clip's first, middle and last frame. Then runs pose_sheet.py in Blender per cameo.

python tools/w3chars/cameo_sheets.py --crowd maps/w3_city.crowd --cameo-glas DIR --jobs job_clips.json
    --base C:/xenjk-game/GameData/base --packs PACKS --out DIR [--only a,b] [--blender EXE] [--head]
"""
import argparse
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import cameo_jobs  # noqa: E402

SRC_PACK = {'w3b_citizen_m': 'zz_w3b_citizen_m_a.pk3', 'w3b_citizen_f': 'zz_w3b_citizen_f_a.pk3'}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--crowd', required=True)
    ap.add_argument('--cameo-glas', required=True)
    ap.add_argument('--jobs', required=True)
    ap.add_argument('--base', required=True)
    ap.add_argument('--packs', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--only', default='')
    ap.add_argument('--blender', default=r'C:\Program Files\Blender Foundation\Blender 5.1\blender.exe')
    ap.add_argument('--head', action='store_true')
    ap.add_argument('--max-rows', type=int, default=40)
    a = ap.parse_args()
    models = json.load(open(a.jobs))['models']
    os.makedirs(a.out, exist_ok=True)
    only = set(x for x in a.only.split(',') if x)
    jobs = {}
    for line in open(a.crowd, encoding='latin-1'):
        t = line.split()
        if t[:1] == ['job']:
            jobs.setdefault(t[1], []).append(t)
    for f in sorted(os.listdir(a.cameo_glas)):
        if not f.endswith('.json'):
            continue
        r = json.load(open(os.path.join(a.cameo_glas, f)))
        cameo = r.get('cameo')
        if not cameo or (only and cameo not in only):
            continue
        sex = 'woman' if cameo in cameo_jobs_sex() else 'man'
        src = 'w3b_citizen_f' if sex == 'woman' else 'w3b_citizen_m'
        back = {(c, d): (s, e) for s, e, c, d in r['mapping']}
        rows, seen = [], set()
        for t in jobs.get(cameo, []):
            i = 3
            while i < len(t):
                if t[i] in ('start', 'stop', 'loop'):
                    c, d = int(t[i + 1]), int(t[i + 2])
                    if (c, d) not in seen and (c, d) in back:
                        seen.add((c, d))
                        s, e = back[(c, d)]
                        n = d - c
                        mom = [0, n // 2, n - 1]
                        rows.append(dict(label=[t[2], '%s %d-%d' % (t[i], c, d), 'src %d-%d' % (s, e)],
                                         frames=[[c + k, s + k] for k in mom]))
                    i += 6
                else:
                    i += 2
        rows = rows[:a.max_rows]
        pk = cameo_jobs.winner(a.base, 'models/players/%s/model.glm' % cameo)
        spec = dict(title='%s: %d clips (cameo | %s)' % (cameo, len(rows), src),
                    models=[dict(name=cameo[:14], pk3=pk, model=cameo, gla=os.path.join(a.cameo_glas, 'work', cameo, os.path.basename(r['gla']))),
                            dict(name=src, pk3=os.path.join(a.packs, SRC_PACK[src]), model=src, gla=models[src]['gla'])],
                    rows=rows)
        sp = os.path.join(a.out, cameo + '.json')
        json.dump(spec, open(sp, 'w'), indent=1)
        cmd = [a.blender, '-b', '-noaudio', '--python', os.path.join(HERE, 'pose_sheet.py'), '--', sp,
               os.path.join(a.out, cameo + '.jpg'), '--size', '200x280'] + (['--head'] if a.head else [])
        print(cameo, len(rows), 'rows', flush=True)
        p = subprocess.run(cmd, capture_output=True, text=True)
        if p.returncode:
            print(p.stdout[-2000:], p.stderr[-2000:])


def cameo_jobs_sex():
    sys.path.insert(0, os.path.join(HERE, '..', 'levelport'))
    import w3crowd
    return {k for k, v in w3crowd.CAMEO_SEX.items() if v == 'woman'}


if __name__ == '__main__':
    main()
