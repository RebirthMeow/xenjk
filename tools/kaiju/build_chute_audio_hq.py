#!/usr/bin/env python3
"""Build zz_xenjk_chute_hq.pk3 from authentic JKA assets0.pk3 wind & heavy cloth foley SFX."""

from __future__ import annotations

import os
import pathlib
import subprocess
import tempfile
import zipfile
import sys as _sys
_sys.path.insert(0, str(__import__('pathlib').Path(__file__).resolve().parents[1]))  # tools/
import xenjk_paths  # noqa: E402  (the game and local folders from any worktree)

GAMEDATA = xenjk_paths.gamedata()
ASSETS0 = GAMEDATA / 'base' / 'assets0.pk3'
ASSETS1 = GAMEDATA / 'base' / 'assets1.pk3'
OUT_PK3 = xenjk_paths.research('kaiju-test', 'one-take', 'home', 'base', 'zz_xenjk_chute_hq.pk3')
SCRATCH = xenjk_paths.research('kaiju-test', 'chute_hq_out')


def run_ff(args: list[str]) -> None:
    subprocess.run(['ffmpeg', '-y', '-hide_banner', '-loglevel', 'error'] + args, check=True)


def main() -> None:
    SCRATCH.mkdir(parents=True, exist_ok=True)
    OUT_PK3.parent.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory() as td:
        tmp = pathlib.Path(td)
        with zipfile.ZipFile(ASSETS0, 'r') as z0:
            sources = [
                'sound/ambience/bespin/bespin_wind.wav',
                'sound/ambience/outdoor/windy1_lp.wav',
                'sound/ambience/prototype/windmix1.wav',
                'sound/effects/cloth1.mp3',
                'sound/effects/cloth2.mp3',
                'sound/effects/cloth3.mp3',
                'sound/effects/grab_cloth1.mp3',
                'sound/effects/grab_cloth3.mp3',
                'sound/effects/air_burst.mp3',
                'sound/ambience/waterfall_huge_close.wav',
                'sound/player/bodyfall_water1.mp3',
                'sound/player/bodyfall_water3.mp3',
                'sound/effects/water_drain.mp3',
                'sound/weapons/force/speed.mp3',
                'sound/weapons/force/absorb.mp3',
            ]
            for s in sources:
                (tmp / pathlib.Path(s).name).write_bytes(z0.read(s))
        with zipfile.ZipFile(ASSETS1, 'r') as z1:
            blaster_blob_tga = z1.read('gfx/effects/blaster_blob.tga')

        # 1. Freefall wind.wav: rich authentic JKA bespin_wind layered with subtle deep windmix1 rush (44.1 kHz mono, clean seamless loop!)
        wind_out = SCRATCH / 'wind.wav'
        run_ff([
            '-i', str(tmp / 'bespin_wind.wav'),
            '-i', str(tmp / 'windmix1.wav'),
            '-filter_complex',
            '[0]aresample=44100,asetrate=44100*1.08,aresample=44100,volume=0.82[w0];'
            '[1]aresample=44100,aloop=loop=1:size=141120,atrim=0:4.18,lowpass=f=900,volume=0.38[w1];'
            '[w0][w1]amix=inputs=2:duration=shortest:normalize=0,highpass=f=35,alimiter=limit=0.88[m];'
            '[m]afade=t=in:st=0:d=0.06,afade=t=out:st=4.10:d=0.08',
            '-ac', '1', '-ar', '44100', '-sample_fmt', 's16', str(wind_out),
        ])

        # 2. Parachute deploy open.wav: authentic JKA heavy cloth foley (cloth1 + pitched-down big-canopy cloth2 + grab_cloth1 snap + gentle air_burst fill!)
        open_out = SCRATCH / 'open.wav'
        run_ff([
            '-i', str(tmp / 'cloth1.mp3'),
            '-i', str(tmp / 'cloth2.mp3'),
            '-i', str(tmp / 'grab_cloth1.mp3'),
            '-i', str(tmp / 'air_burst.mp3'),
            '-filter_complex',
            '[0]aresample=44100,volume=1.15[c1];'
            '[1]aresample=44100,asetrate=44100*0.76,aresample=44100,adelay=110|110,volume=1.35[c2];'
            '[2]aresample=44100,asetrate=44100*0.84,aresample=44100,adelay=240|240,volume=1.25[c3];'
            '[3]aresample=44100,lowpass=f=650,adelay=160|160,volume=0.45[ab];'
            '[c1][c2][c3][ab]amix=inputs=4:duration=longest:normalize=0,atrim=0:1.45,alimiter=limit=0.92',
            '-ac', '1', '-ar', '44100', '-sample_fmt', 's16', str(open_out),
        ])

        # 3. Parachute glide flap.wav: authentic JKA outdoor windy1_lp open-sky breeze + subtle distant cloth flutter!
        flap_out = SCRATCH / 'flap.wav'
        run_ff([
            '-i', str(tmp / 'windy1_lp.wav'),
            '-i', str(tmp / 'cloth3.mp3'),
            '-filter_complex',
            '[0]aresample=44100,atrim=0:4.20,volume=0.62[b];'
            '[1]aresample=44100,asetrate=44100*0.80,aresample=44100,adelay=900|900,volume=0.28[f1];'
            '[1]aresample=44100,asetrate=44100*0.74,aresample=44100,adelay=2650|2650,volume=0.24[f2];'
            '[b][f1][f2]amix=inputs=3:duration=first:normalize=0,alimiter=limit=0.80',
            '-ac', '1', '-ar', '44100', '-sample_fmt', 's16', str(flap_out),
        ])

        # 4. Parachute stow.wav: authentic JKA heavy cloth collapse (cloth3 + grab_cloth3)!
        stow_out = SCRATCH / 'stow.wav'
        run_ff([
            '-i', str(tmp / 'cloth3.mp3'),
            '-i', str(tmp / 'grab_cloth3.mp3'),
            '-filter_complex',
            '[0]aresample=44100,asetrate=44100*0.85,aresample=44100,volume=1.10[s1];'
            '[1]aresample=44100,adelay=160|160,volume=0.95[s2];'
            '[s1][s2]amix=inputs=2:duration=longest:normalize=0,atrim=0:1.15,alimiter=limit=0.88',
            '-ac', '1', '-ar', '44100', '-sample_fmt', 's16', str(stow_out),
        ])

        # 5. Giant Kaiju water-breach surge & splash (44.1 kHz): pitched-down JKA water splashes + roaring waterfall surge!
        water_out = SCRATCH / 'water_breach.wav'
        run_ff([
            '-i', str(tmp / 'bodyfall_water1.mp3'),
            '-i', str(tmp / 'bodyfall_water3.mp3'),
            '-i', str(tmp / 'waterfall_huge_close.wav'),
            '-i', str(tmp / 'water_drain.mp3'),
            '-filter_complex',
            '[0]aresample=44100,asetrate=44100*0.58,aresample=44100,volume=1.55[w1];'
            '[1]aresample=44100,asetrate=44100*0.48,aresample=44100,adelay=180|180,volume=1.45[w2];'
            '[2]aresample=44100,atrim=0:2.45,afade=t=in:st=0:d=0.18,afade=t=out:st=1.45:d=1.00,lowpass=f=2400,volume=1.15[wf];'
            '[3]aresample=44100,asetrate=44100*0.65,aresample=44100,adelay=120|120,atrim=0:2.0,afade=t=out:st=1.2:d=0.8,volume=0.85[wd];'
            '[w1][w2][wf][wd]amix=inputs=4:duration=longest:normalize=0,atrim=0:2.50,alimiter=limit=0.92',
            '-ac', '1', '-ar', '44100', '-sample_fmt', 's16', str(water_out),
        ])

        # 6. Blade Mode slow-mo enter bass-drop whoosh (44.1 kHz): JKA Force Speed pitched down + deep absorb swell!
        bm_enter_out = SCRATCH / 'bm_enter.wav'
        run_ff([
            '-i', str(tmp / 'speed.mp3'),
            '-i', str(tmp / 'absorb.mp3'),
            '-filter_complex',
            '[0]aresample=44100,asetrate=44100*0.62,aresample=44100,lowpass=f=1800,volume=1.35[sp];'
            '[1]aresample=44100,asetrate=44100*0.52,aresample=44100,lowpass=f=420,volume=1.10[ab];'
            '[sp][ab]amix=inputs=2:duration=shortest:normalize=0,atrim=0:1.10,afade=t=out:st=0.72:d=0.38,alimiter=limit=0.92',
            '-ac', '1', '-ar', '44100', '-sample_fmt', 's16', str(bm_enter_out),
        ])

        # 7. Blade Mode time-snap exit crack (44.1 kHz): tight reversed Force Speed snap + crisp air_burst!
        bm_exit_out = SCRATCH / 'bm_exit.wav'
        run_ff([
            '-i', str(tmp / 'speed.mp3'),
            '-i', str(tmp / 'air_burst.mp3'),
            '-filter_complex',
            '[0]aresample=44100,atrim=0:0.42,areverse,asetrate=44100*1.28,aresample=44100,volume=1.25[sp];'
            '[1]aresample=44100,atrim=0:0.32,highpass=f=320,volume=1.05[ab];'
            '[sp][ab]amix=inputs=2:duration=longest:normalize=0,atrim=0:0.55,afade=t=out:st=0.30:d=0.25,alimiter=limit=0.92',
            '-ac', '1', '-ar', '44100', '-sample_fmt', 's16', str(bm_exit_out),
        ])

        # Classic Star Wars Imperial RED E-11 blaster bolt EFX (overrides zzzzweapon-mods.pk3 blue bolts cleanly!)
        red_blaster_efx = (
            '// Classic Imperial Red Blaster Bolt\n'
            'Line\n{\n'
            '\torigin\t12 0 0\n'
            '\torigin2\t-110 0 0\n'
            '\tflags\tuseAlpha\n'
            '\twidth\n\t{\n\t\tstart\t2.2\t2.6\n\t}\n'
            '\talpha\n\t{\n\t\tstart\t0.85\t0.95\n\t}\n'
            '\trgb\n\t{\n\t\tstart\t1.0 0.78 0.72\t1.0 0.85 0.80\n\t}\n'
            '\tshader\n\t[\n\t\tgfx/effects/blaster_blob\n\t]\n}\n'
            'Line\n{\n'
            '\torigin\t20 0 0\n'
            '\torigin2\t-125 0 0\n'
            '\twidth\n\t{\n\t\tstart\t6.5\t8.0\n\t}\n'
            '\talpha\n\t{\n\t\tstart\t0.95\t1.0\n\t}\n'
            '\trgb\n\t{\n\t\tstart\t1.0 0.04 0.02\t1.0 0.14 0.08\n\t}\n'
            '\tshader\n\t[\n\t\tgfx/effects/whiteGlow\n\t]\n}\n'
            'particle\n{\n'
            '\torigin\t-4 0 0\n'
            '\tsize\n\t{\n\t\tstart\t3.0\t3.6\n\t}\n'
            '\trgb\n\t{\n\t\tstart\t1.0 0.08 0.04\t1.0 0.22 0.10\n\t}\n'
            '\tshader\n\t[\n\t\tgfx/effects/whiteGlow\n\t]\n}\n'
        ).encode('ascii')

        files = {
            'sound/xenjk/chute/wind.wav': wind_out.read_bytes(),
            'sound/xenjk/chute/open.wav': open_out.read_bytes(),
            'sound/xenjk/chute/flap.wav': flap_out.read_bytes(),
            'sound/xenjk/chute/stow.wav': stow_out.read_bytes(),
            'sound/xenjk/chute/water_breach.wav': water_out.read_bytes(),
            'sound/xenjk/chute/bm_enter.wav': bm_enter_out.read_bytes(),
            'sound/xenjk/chute/bm_exit.wav': bm_exit_out.read_bytes(),
            'effects/blaster/shot.efx': red_blaster_efx,
            'effects/blaster/npcshot.efx': red_blaster_efx,
            'gfx/effects/blaster_blob.tga': blaster_blob_tga,
        }
        with zipfile.ZipFile(OUT_PK3, 'w', compression=zipfile.ZIP_STORED) as zf:
            for name, data in files.items():
                zf.writestr(name, data)
                print(f'Packed {name}: {len(data):,} bytes')
        print(f'Wrote {OUT_PK3}')

        # Also build a quick audition clip (bm_enter -> bm_exit -> water_breach) so we can verify audio quality!
        run_ff([
            '-i', str(bm_enter_out), '-i', str(bm_exit_out), '-i', str(water_out),
            '-filter_complex',
            '[0]asetpts=PTS-STARTPTS[a0];'
            '[1]asetpts=PTS-STARTPTS[a1];'
            '[2]asetpts=PTS-STARTPTS[a2];'
            '[a0][a1][a2]concat=n=3:v=0:a=1',
            '-ar', '44100', str(SCRATCH / 'trailer_fx_audition.wav'),
        ])


if __name__ == '__main__':
    main()
