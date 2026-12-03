"""Give each crowd cameo the W3 job clips its spots play: their own GLA plus the clips, as an override pack.

python tools/w3chars/cameo_jobs.py --needs cameo_needs.json --jobs job_clips.json --base C:/xenjk-game/GameData/base
    --out DIR [--only a,b]

needs (w3crowd.py --cameo-needs): cameo -> sex, src (the townsfolk look whose GLA has the clips), ranges.
For each cameo: its installed GLA (the last pack holding the GLM's animName.gla, in load order) + gla_retarget.py with
those ranges -> DIR/<pack stem>_w3jobs.pk3 (sorts after the pack it overrides) and DIR/<cameo>.json (the report with
the src -> dst frame mapping that w3crowd.py --cameo-glas reads).

Relaxed rest (Install 64's fix): Spike and Yusuke had none, so every frame gets it (Yusuke's collarbones 20 deg: shrug -2.18 = Kyle's; 10 left -1.52); Faye's GLAs have it in their own
frames, so the appended W3 frames get it too.
"""
import argparse
import glob
import json
import os
import subprocess
import sys
import zipfile

# (collarbones down, cranium chin-up, every frame): set by eye from side views at BOTH_STAND1 against Dante, Hitagi and
# Faye (level gaze) and from twist_check's shrug (Kyle -2.19; about 0.07 u a degree); every frame = the GLA never had it
RELAX = {'bebop_spike': ('10', '13', True), 'yyh_yusuke': ('20', '0', True),
         'fma_rizahawkeye_blackuniform': ('5', '15', True), 'fmadc_lust': ('0', '25', True),
         'mgsv_bigboss': ('0', '15', True), 'ff13_lightning': ('7', '8', True), 'eva_shinji_school': ('0', '6', True),
         'bebop_faye_cs': ('10', '13', False), 'bebop_faye_suit': ('10', '13', False)}
# finger chains a convert skinned to the wrong bones (gla_retarget.py --finger-map), on the appended W3 frames
FINGERS = {'dmc_dante': 'l_d1:l_d2,r_d1:r_d2'}
HERE = os.path.dirname(os.path.abspath(__file__))


def winner(base, member):
    """the last pk3 in load order holding member"""
    last = None
    # the engine's pack order (FS_PathCmp): names compared uppercased, so '_' sorts above letters (z__ beats zz_)
    for pk in sorted(glob.glob(os.path.join(base, '*.pk3')), key=lambda x: os.path.basename(x).upper()):
        try:
            with zipfile.ZipFile(pk) as z:
                if member in {n.lower() for n in z.namelist()}:
                    last = pk
        except zipfile.BadZipFile:
            continue
    return last


def anim_name(base, cameo):
    glm = 'models/players/%s/model.glm' % cameo
    pk = winner(base, glm)
    with zipfile.ZipFile(pk) as z:
        n = [x for x in z.namelist() if x.lower() == glm][0]
        return z.read(n)[72:136].split(b'\0')[0].decode().lower()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--needs', required=True)
    ap.add_argument('--jobs', required=True)
    ap.add_argument('--base', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--only', default='')
    a = ap.parse_args()
    needs = json.load(open(a.needs))
    models = json.load(open(a.jobs))['models']
    os.makedirs(a.out, exist_ok=True)
    only = set(x for x in a.only.split(',') if x)
    for cameo, n in sorted(needs.items()):
        if only and cameo not in only:
            continue
        gla = anim_name(a.base, cameo) + '.gla'
        pk = winner(a.base, gla)
        work = os.path.join(a.out, 'work', cameo)
        os.makedirs(work, exist_ok=True)
        dst = os.path.join(work, 'installed.gla')
        with zipfile.ZipFile(pk) as z:
            m = [x for x in z.namelist() if x.lower() == gla][0]
            open(dst, 'wb').write(z.read(m))
        out = os.path.join(work, os.path.basename(gla))
        rep = os.path.join(a.out, cameo + '.json')
        cmd = [sys.executable, '-I', os.path.join(HERE, 'gla_retarget.py'), '--dst', dst, '--out', out,
               '--src', models[n['src']]['gla'], '--ranges', ','.join('%d:%d' % tuple(r) for r in n['ranges']),
               '--json', rep]
        if cameo in RELAX:
            c, d, every = RELAX[cameo]
            cmd += ['--relax', c, d] + (['--relax-all'] if every else [])
        if cameo in FINGERS:
            cmd += ['--finger-map', FINGERS[cameo]]
        print(cameo, gla, 'from', os.path.basename(pk), len(n['ranges']), 'clips', flush=True)
        subprocess.run(cmd, check=True, stdout=subprocess.DEVNULL)
        r = json.load(open(rep))
        r.update(cameo=cameo, gla=gla, overrides=os.path.basename(pk), relax=RELAX.get(cameo))
        # after the pack it overrides; named for the cameo too when that pack holds other GLAs (the z__ rider pack)
        with zipfile.ZipFile(pk) as z:
            shared = sum(1 for x in z.namelist() if x.lower().endswith('.gla')) > 1
        pack = os.path.join(a.out, os.path.splitext(os.path.basename(pk))[0] + ('_' + cameo if shared else '')
                            + '_w3jobs.pk3')
        with zipfile.ZipFile(pack, 'w', zipfile.ZIP_DEFLATED) as z:
            z.write(out, m)
        r['pack'] = pack
        r['pack_bytes'] = os.path.getsize(pack)
        json.dump(r, open(rep, 'w'), indent=1)
        print('   ->', os.path.basename(pack), r['frames'], 'frames', r['retarget'], flush=True)


if __name__ == '__main__':
    main()
