"""Crossverse dream trailer, first pass: record each shot as a demo in the installed game, render it with the engine's
ffmpeg video export, then cut the shots together with title cards.

python tools/crossverse/trailer.py <out_dir> shot [shot ...]   record + render the named shots
python tools/crossverse/trailer.py <out_dir> --edit             cut <out_dir>/<shot>/<shot>.mp4 files into trailer.mp4

Shots: drop (Beauclair: the destroyer's bow, step off, skydive, canopy), kabuki (Night City Kabuki: Gojira wakes and
walks; Tifa boards the EVA; EVA vs Gojira, breath, Blade Mode; Kiryu walks in).
Runs the installed game ($XENJK_GAMEDATA, Install 141 or later) from a private home: hidden window, no network,
dummy audio device (the game's own sound still goes into the video), music off. Run through game_lock.py.
"""
import os
import shutil
import re
import subprocess
import sys
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # tools/
import xenjk_paths  # noqa: E402  (the game and local folders from any worktree)

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import renderer_bench as rb  # noqa: E402

GAME = xenjk_paths.gamedata()
TIFA = 'ff7r_tifa__full4/default'
W, H, FPS = 1280, 720, 60


def wt(n):
    return f'wait {max(1, int(n))}'


BASE_SETS = {
    'r_mode': '-1', 'r_customwidth': str(W), 'r_customheight': str(H), 'r_fullscreen': '0', 'r_noborder': '1',
    's_volume': '0.8', 's_musicvolume': '0', 's_muteWhenMinimized': '0', 's_muteWhenUnfocused': '0',
    'cl_motd': '0', 'cl_autoRecordDemo': '0', 'com_maxfps': str(FPS), 'com_maxfpsMinimized': str(FPS),
    'com_maxfpsUnfocused': str(FPS), 'g_gametype': '0', 'bot_enable': '0', 'con_notifytime': '0',
    'cg_drawFPS': '0', 'cg_drawTimer': '0', 'cg_scorePlums': '0', 'cg_draw2D': '0', 'cg_thirdPerson': '1',
    'g_spawnInvulnerability': '0', 'model': TIFA, 'r_cloth': '1', 'g_kaijuDebug': '1',
}

# Beauclair launch settings from Play_Beauclair.bat (read at map load)
BEAUCLAIR = ['r_sceneTerrainPush', '1', 'r_sceneLodBias', '2', 'r_sceneSpecAA', '0.18', 'r_sceneHideBand', '8',
             'r_sceneTreeWindShadows', '2', 'r_sceneShadowNearReach', '800', 'r_ssaoWorld', '0', 'r_charLinear', '3',
             'r_charHairNorm', '1', 'r_charHairOcc', '1', 'r_charHairOccAmbient', '1', 'r_sceneWaterChars', '1']

# Kabuki for the trailer: Gojira awake on the long street walking toward the EVA's gantry; Kiryu after Gojira
KABUKI_ENTS = """// trailer: 20x giants (over Kabuki's ~1300 u skyline). Gojira asleep across the long street, facing the EVA's
// gantry; it wakes when the EVA comes within 2400 u. Kiryu comes after Gojira falls.
{ "classname" "misc_kaiju" "targetname" "gojira" "scale" "20" "origin" "1300 281 34" "angle" "180" "fight" "1"
  "wakerange" "2400" "target" "gojira_down" }
{ "classname" "misc_eva" "scale" "20" "origin" "-1500 281 34" "angle" "0" "cage" "1" }
{ "classname" "target_delay" "targetname" "gojira_down" "wait" "2" "target" "kiryu" }
{ "classname" "path_corner" "targetname" "kir_a" "target" "kir_b" "origin" "2200 1200 34" }
{ "classname" "path_corner" "targetname" "kir_b" "target" "kir_a" "origin" "-600 1200 34" }
{ "classname" "misc_kaiju" "targetname" "kiryu" "spawnflags" "1" "species" "kiryu" "scale" "20"
  "origin" "2200 1200 34" "angle" "180" "fight" "1" "wakerange" "0" "path" "kir_a" }
"""


WAITS_PER_SECOND = 133  # measured: console waits under g_synchronousClients 1 at com_maxfps 60 (480 waits = 3.6 s)


def ws(seconds):
    return wt(seconds * WAITS_PER_SECOND)


def shot_drop(home):
    (home / 'base' / 'maps').mkdir(parents=True, exist_ok=True)
    # a comment-only file shadows zz_w3_city_ship.pk3's (the ship parked far out as scenery): auto parks it over the town
    (home / 'base' / 'maps' / 'w3_city.destroyer').write_text('// trailer: auto placement over the spawns\n',
                                                               encoding='utf-8')
    sets = dict(BASE_SETS, g_destroyer='auto', cg_thirdPersonRange='90', cg_fov='90')
    rec = ['devmap w3_city', wt(900), 'togglemenu', wt(20), 'team free', wt(120), 'god', 'notarget', 'weapon 2',
           wt(10), 'destroyer', wt(120), 'g_synchronousClients 1', wt(10), 'record drop', ws(1.5), 'echo T_RUN',
           '+forward']
    for _ in range(12):
        rec += [ws(1), 'viewpos']
    rec += ['-forward']
    for _ in range(30):
        rec += [ws(1), 'viewpos']
    rec += ['stoprecord', wt(20), 'quit']
    return sets, BEAUCLAIR, rec, ['drop']


def shot_kabuki(home):
    (home / 'base' / 'maps').mkdir(parents=True, exist_ok=True)
    (home / 'base' / 'maps' / 'cp_kabuki.addents').write_text(KABUKI_ENTS, encoding='utf-8')
    sets = dict(BASE_SETS, cg_fov='80')
    vp = lambda n: [x for _ in range(n) for x in (ws(1), 'viewpos')]
    rec = ['devmap cp_kabuki', wt(400), 'togglemenu', wt(20), 'g_synchronousClients 1', wt(10),
           # 1: from the EVA's gantry, a spectator's view down the long street: Gojira roars and walks
           'team spectator', ws(1), 'setviewpos -100 -2600 900 85', ws(0.3), '+lookdown', wt(4), '-lookdown', ws(0.3), 'record k1_gojira', ws(0.5), 'echo T_K1',
           'kaiju_roar'] + vp(7) + ['stoprecord', wt(10),
           # 2: Tifa walks up to the kneeling EVA and boards it
           'team free', ws(2), 'god', 'notarget', 'weapon 2', 'setviewpos -1720 -120 40 60', ws(1),
           'record k2_board', ws(0.5), 'echo T_K2', '+forward', ws(0.8), '-forward', ws(0.3), '+use', wt(15), '-use']
    rec += vp(9) + ['stoprecord', wt(10),
           # 3: the EVA walks out to meet Gojira (notarget off: it is a target now), takes the breath, slashes
           'notarget', 'record k3_fight', ws(0.3), 'echo T_K3', '+forward', ws(3), '-forward', 'viewpos',
           ws(2.5), '+attack', wt(25), '-attack', ws(1.0), 'viewpos',
           'stoprecord', wt(10),
           # 4: Blade Mode: four cuts through Gojira, then let go
           'record k4_blade', ws(0.3), 'echo T_K4', '+blademode', ws(0.8), 'blademode_cut 35', ws(0.8),
           'blademode_cut -35', ws(0.8), 'blademode_cut 0', ws(0.8), 'blademode_cut 90', ws(1), '-blademode',
           ws(2.5), 'viewpos', 'stoprecord', wt(10),
           # 5: Kiryu walks in down the parallel street, seen from above the EVA
           'team spectator', ws(1), 'setviewpos -100 -2600 900 85', ws(0.3), '+lookdown', wt(4), '-lookdown', ws(0.3), 'record k5_kiryu', ws(0.3),
           'echo T_K5'] + vp(7) + ['stoprecord', wt(20), 'quit']
    return sets, [], rec, ['k1_gojira', 'k2_board', 'k3_fight', 'k4_blade', 'k5_kiryu']


BUILD = Path(__file__).resolve().parents[2] / 'build' / 'x64' / 'Release'
SHIP = '22527 125 8756 180'  # bow deck over the town's east edge, facing west; the hull runs east over the bay


def shot_beau(home):
    """The whole dream on Beauclair, one session: each beat its own demo, all in one world under the destroyer."""
    for f in ('jampgamex86_64.dll', 'cgamex86_64.dll'):  # the branch's build (breath impact fix) over the installed
        shutil.copy2(BUILD / f, home / 'base' / f)
    sets = dict(BASE_SETS, g_destroyer=SHIP, cg_fov='90', cg_ambienceVolume='0', fraglimit='0', timelimit='0',
                cg_noTaunt='1', cl_pitchspeed='140', cl_yawspeed='140', g_evaScale='46.0', cg_evaSpearCam='1',
                cg_evaCockpitCutin='1', cg_evaSaberColor='1', g_kaijuAggroRange='0', cg_thirdPersonRange='110')
    vp = lambda n, step=1.0: [x for _ in range(n) for x in (ws(step), 'viewpos')]
    rec = ['devmap w3_city', wt(900), 'togglemenu', wt(20), 'team free', wt(120), 'god', 'notarget',
           'give weaponnum 10', 'give ammo', 'weapon 2', 'g_synchronousClients 1', wt(10),
           # b1: the bow, the run, off the tip, the skydive west over the town, the canopy
           'destroyer', ws(1), 'record b1_drop', ws(0.3), 'echo T_B1', '+forward'] + vp(13) + ['+moveup', ws(0.15), '-moveup'] + vp(3) + ['-forward', 'stoprecord',
           # a fresh body for the swing (the canopy would otherwise carry over): respawn, re-arm
           'kill', ws(1.5), '+attack', wt(5), '-attack', ws(1.0), 'god', 'notarget', 'give weaponnum 10', 'give ammo',
           'weapon 2', ws(0.3),
           # b2: a web swing east along the street toward the plaza, letting go over the street
           'setviewpos 2000 -200 3900 0', ws(0.2), 'record b2_swing', 'echo T_B2', '+use', '+forward'] + vp(5, 0.6) + \
          ['-use'] + vp(4, 0.6) + ['-forward', ws(0.3), 'stoprecord', 'viewpos',
           # Gojira stands at the waterfront end of the street, facing her; the EVA kneels on the plaza behind her
           'kaiju 58 block at 8700 -380 650 180', 'eva 46 at 3475 -919 3007 34 nocage', ws(0.5),
           # b3: on foot, the flechette into stormtroopers; Gojira roars and sweeps his tail; she turns for the EVA
           'weapon 10', 'setviewpos 5150 -150 2560 0', ws(0.4), 'npc spawn stormtrooper', ws(0.2),
           'npc spawn stormtrooper', ws(0.2), 'npc spawn stormtrooper', ws(0.3), 'setviewpos 4776 -143 2540 0', ws(0.6),
           'record b3_street', 'echo T_B3', ws(0.3), '+attack', ws(1.8), '-attack', 'kaiju_roar', ws(1.4),
           'kaiju_whip', ws(1.6), 'viewpos', 'stoprecord',
           # b4: at the EVA's knee: Use, the plug, the cockpit, the rise
           'weapon 2', 'setviewpos 3150 -1000 3030 15', ws(0.6), 'record b4_board', 'echo T_B4', '+use', wt(15), '-use'] + \
          vp(8) + ['viewpos',
           # the giants for the EVA's fight: Gojira out in the bay under the hull, past Blade Mode's reach; Kiryu
           # fighting, 3000 u ahead of the EVA (he settles onto the slope and comes on)
           'kaiju_clear', ws(0.2), 'kaiju 58 block at 12500 5200 2000 214', 'mecha 35 at 5962 759 2600 214 fight',
           ws(1.5), 'stoprecord',
           # b5: Kiryu advances and fires; Blade Mode, four cuts through him
           'record b5_blade', 'echo T_B5', ws(2.5), '+blademode', ws(0.7), 'blademode_cut 0', ws(0.7),
           'blademode_cut -35', ws(0.7), 'blademode_cut 35', ws(0.7), 'blademode_cut 90', ws(0.8), '-blademode',
           'bm_exit', ws(0.3), 'timescale 1', ws(2.0), 'viewpos', 'stoprecord', 'bm_exit', 'timescale 1',
           # b6: Gojira roars in the bay; the spear throw pins him to the destroyer's hull
           'record b6_spear', 'echo T_B6', 'kaiju_roar', ws(1.5), '+altattack', wt(20), '-altattack'] + vp(7) + \
          ['stoprecord',
           # b7: out of the EVA, her back to the pinned Gojira, Tifa celebrates
           # (the stormtroopers trail her across town; clear them, and stand her on the street facing west so the camera,
           # turned to face her, looks east and up at the hull and Gojira pinned under it; bow needs Duel, so a flip)
           'eva_exit', ws(2.5), 'timescale 1', 'npc kill all', 'give weaponnum 2', 'weapon 2', ws(0.3),
           'setviewpos 4776 -143 2540 180', ws(1.2), 'record b7_win', 'echo T_B7', ws(0.4), 'taunt', ws(1.4),
           '+back', '+moveup', ws(0.25), '-moveup', ws(0.9), '-back', ws(0.6), 'taunt', ws(1.6), 'viewpos',
           'stoprecord', wt(20), 'quit']
    return sets, BEAUCLAIR, rec, ['b1_drop', 'b2_swing', 'b3_street', 'b4_board', 'b5_blade', 'b6_spear', 'b7_win']


SHOTS = {'drop': shot_drop, 'kabuki': shot_kabuki, 'beau': shot_beau}
# per-demo render settings (client cvars that the demo does not carry)
RENDER = {'k1_gojira': {'cg_fov': '70'}, 'k5_kiryu': {'cg_fov': '70'}, 'k4_blade': {'cg_bladeModeDemoScale': '5.0', 'cg_thirdPersonAngle': '35'},
          'k3_fight': {'cg_thirdPersonAngle': '40'},
          'b5_blade': {'cg_bladeModeDemoScale': '5.0', 'cg_thirdPersonAngle': '30'},
          'b3_street': {'cg_thirdPersonAngle': '22', 'cg_thirdPersonPitchOffset': '-10', 'cg_thirdPersonRange': '140', 'cg_fov': '100'},
          'b6_spear': {'cg_bladeModeDemoScale': '1.0'},
          'b7_win': {'cg_thirdPersonAngle': '205', 'cg_thirdPersonPitchOffset': '-18', 'cg_thirdPersonRange': '120', 'cg_fov': '85', 'cg_bladeModeDemoScale': '1.0'}}


def run_client(home, extra, cfg, timeout, until=None):
    args = [str(GAME / 'bin64' / 'xenjk.x86_64.exe'), '+set', 'fs_basepath', str(GAME), '+set', 'fs_homepath',
            str(home), '+set', 'fs_game', 'base', '+set', 'logfile', '2', '+set', 'net_enabled', '0', '+set',
            'net_ip', '127.0.0.1', '+set', 'sv_pure', '0', '+set', 'sv_cheats', '1', '+set', 'cl_renderer',
            'rd-vulkan', '+set', 'in_mouse', '0', '+set', 'in_nograb', '1']
    for i in range(0, len(extra), 2):
        args += ['+set', extra[i], extra[i + 1]]
    args += ['+exec', cfg]
    # a previous run's log still holds the `until` line until the client truncates it
    (home / 'base' / 'qconsole.log').unlink(missing_ok=True)
    old = os.environ.get('SDL_AUDIODRIVER')
    os.environ['SDL_AUDIODRIVER'] = 'dummy'
    fg = rb.foreground_window()
    try:
        proc = rb.client_popen(args, str(GAME / 'bin64'))
    finally:
        if old is None:
            os.environ.pop('SDL_AUDIODRIVER', None)
        else:
            os.environ['SDL_AUDIODRIVER'] = old
    log = home / 'base' / 'qconsole.log'
    t0, status = time.time(), 'timeout'
    while time.time() - t0 < timeout:
        rb.hide_client_windows(proc.pid, fg)
        if proc.poll() is not None:
            status = f'exited {proc.returncode}'
            break
        if until and log.exists() and until in log.read_text(encoding='utf-8', errors='replace'):
            time.sleep(1.0)
            status = 'done'
            break
        time.sleep(0.25)
    rb.stop_client(proc)
    return status, time.time() - t0


def record_and_render(out, name, only=None):
    d = out / name
    home = d / 'home'
    if only is None and d.exists():
        shutil.rmtree(d)
    (home / 'base').mkdir(parents=True, exist_ok=True)
    sets, extra, rec, demos = SHOTS[name](home)
    if only is not None:  # --render a,b: re-render recorded demos with the current RENDER settings
        demos = [x for x in demos if x in only]
    (home / 'base' / 'autoexec.cfg').write_text(''.join(f'seta {k} "{v}"\n' for k, v in sets.items()), encoding='utf-8')
    (home / 'base' / 'record.cfg').write_text('\n'.join(rec) + '\n', encoding='utf-8')
    if only is None:
        st, dt = run_client(home, extra, 'record.cfg', 900)
        shutil.copy2(home / 'base' / 'qconsole.log', d / 'record.log')
        print(f'{name}: record {st} in {dt:.0f}s')
    for demo in demos:
        if not list((home / 'base' / 'demos').glob(demo + '.*')):
            print(f'  {demo}: no demo')
            continue
        rs = dict(RENDER.get(demo, {}))
        for old in (home / 'base' / 'videos').glob(demo + '.*') if (home / 'base' / 'videos').exists() else []:
            old.unlink()
        rend = [f'set {k} "{v}"' for k, v in rs.items()] + [f'set cl_aviFrameRate {FPS}', f'demo {demo}', 'wait 10',
                                                            f'video {demo}']
        (home / 'base' / 'render.cfg').write_text('\n'.join(rend) + '\n', encoding='utf-8')
        log = home / 'base' / 'qconsole.log'
        st, dt = run_client(home, extra, 'render.cfg', 900, until=f'to videos/{demo}.')
        if not [p for p in (home / 'base' / 'videos').glob(demo + '.*')]:
            # the exporter prints differently on some builds: wait for the client to finish the demo
            pass
        shutil.copy2(log, d / f'render_{demo}.log')
        vids = sorted((home / 'base' / 'videos').glob(demo + '.*'), key=lambda p: p.stat().st_size)
        if not vids:
            print(f'  {demo}: no video ({st})')
            continue
        mp4 = d / f'{demo}.mp4'
        subprocess.run(['ffmpeg', '-y', '-v', 'error', '-i', str(vids[-1]), '-c:v', 'libx264', '-preset', 'medium',
                        '-crf', '18', '-pix_fmt', 'yuv420p', '-r', str(FPS), '-c:a', 'aac', '-b:a', '192k',
                        '-ar', '48000', '-ac', '2', '-movflags', '+faststart', str(mp4)], check=True)
        subprocess.run(['ffmpeg', '-y', '-v', 'error', '-i', str(mp4), '-vf', 'fps=1,scale=320:-1,tile=6x4',
                        '-frames:v', '1', str(d / f'{demo}_sheet.jpg')], check=True)
        dur = subprocess.check_output(['ffprobe', '-v', 'error', '-show_entries', 'format=duration', '-of',
                                       'csv=p=0', str(mp4)], text=True).strip()
        print(f'  {demo}: {mp4} {dur}s ({st} in {dt:.0f}s)')


FONT = 'C\\:/Windows/Fonts/arialbd.ttf'

# the cut: (shot_dir/demo, start s, length s, speed), hard cuts in one world, no cards until the end; set from the
# beats' contact sheets (Beauclair rebuild, 2026-11-30)
CUT = 'v2'  # the output name: trailer_<CUT>.mp4
EDL = [
    ('v2e/beau/b1_drop', 1.0, 2.0, 1.0),     # down the destroyer's bow toward the palace
    ('v2e/beau/b1_drop', 10.4, 2.2, 1.0),    # off the tip into the skydive
    ('v2e/beau/b1_drop', 13.0, 2.4, 1.0),    # the canopy opens over the palace
    ('v2e/beau/b2_swing', 0.0, 2.3, 1.0),    # web swing along the street under the hull
    ('v2e/beau/b3_street', 0.0, 1.7, 1.0),   # the flechette into Gojira at the street's end
    ('v2e/beau/b3_street', 2.0, 1.9, 1.0),   # he lights up and roars
    ('v2e/beau/b4_board', 0.1, 2.1, 1.0),    # into the plug, the LCL
    ('v2e/beau/b4_board', 2.9, 2.0, 1.0),    # Unit-01 stands, saber lit
    ('v2e/beau/b5_blade', 1.8, 2.1, 1.0),    # Blade Mode: the cuts through Kiryu
    ('v2e/beau/b5_blade', 3.9, 2.0, 1.0),    # Kiryu in pieces, Gojira next
    ('v2e/beau/b6_spear', 0.0, 0.7, 1.0),   # the spear throw, rings into Gojira
    ('v2e/beau/b6_spear', 1.75, 1.65, 1.0),  # Gojira pinned to the ventral hull
    ('v2e/beau/b7_win_a205', 0.5, 1.0, 1.0),  # Tifa's backflip below the pinned Gojira (camera at 205)
    ('v2e/beau/b7_win_a180', 1.4, 2.05, 1.0), # and her pose under it (camera at 180; the menu shows from 3.6)
]
END_CARDS = [('CROSSVERSE', 2.8), ('SEE YOU AT 7TH HEAVEN', 2.8)]
MUSIC = ('music/t2_wedge/besplat_boss.mp3', 0.0)
SEG_MEAN = -22.0  # dB: every segment's game sound is brought to this mean level (gain capped at +10)  # (assets0.pk3 path, start s)


def atempo(speed):
    chain = []
    while speed > 2.0:
        chain.append('atempo=2.0')
        speed /= 2.0
    return ','.join(chain + [f'atempo={speed:.4f}'])


def edit(out):
    import zipfile
    tmp = out / 'edit'
    if tmp.exists():
        shutil.rmtree(tmp)
    tmp.mkdir()
    parts = []
    enc = ['-r', str(FPS), '-c:v', 'libx264', '-crf', '18', '-pix_fmt', 'yuv420p', '-c:a', 'pcm_s16le', '-ar', '48000',
           '-ac', '2']
    for i, (demo, start, length, speed) in enumerate(EDL):
        p = tmp / f'{i:02d}.mkv'
        d = length / speed
        last = i == len(EDL) - 1
        vf = f'setpts=(PTS-STARTPTS)/{speed},scale={W}:{H}' + (f',fade=t=out:st={d - 0.6:.3f}:d=0.6' if last else '')
        # each segment's game sound to one mean level by a static gain (loudnorm pumps clips this short to full scale)
        base = f'asetpts=PTS-STARTPTS,{atempo(speed)}'
        probe = subprocess.run(['ffmpeg', '-hide_banner', '-ss', str(start), '-t', str(length), '-i',
                                str(out / f'{demo}.mp4'), '-vn', '-af', base + ',volumedetect', '-f', 'null', '-'],
                               capture_output=True, text=True).stderr
        mean = float(re.search(r'mean_volume: (-?[0-9.]+) dB', probe).group(1))
        gain = max(-20.0, min(10.0, SEG_MEAN - mean))
        af = (f'{base},volume={gain:.1f}dB,aresample=48000,'
              f'afade=t=in:d=0.02,afade=t=out:st={d - 0.03:.3f}:d=0.03')
        subprocess.run(['ffmpeg', '-y', '-v', 'error', '-ss', str(start), '-t', str(length), '-i',
                        str(out / f'{demo}.mp4'), '-vf', vf, '-af', af, '-t', f'{d:.3f}'] + enc + [str(p)], check=True)
        parts.append(p)
    # the end card: the only black in the trailer
    for j, (text, secs) in enumerate(END_CARDS):
        p = tmp / f'card{j}.mkv'
        vf = (f"drawtext=fontfile='{FONT}':text='{text}':fontcolor=white:fontsize={54 if j == 0 else 40}:"
              f"x=(w-text_w)/2:y=(h-text_h)/2:alpha='min(1,min(t/0.5,({secs}-t)/0.5))'")
        subprocess.run(['ffmpeg', '-y', '-v', 'error', '-f', 'lavfi', '-i', f'color=c=black:s={W}x{H}:r={FPS}:d={secs}',
                        '-f', 'lavfi', '-i', 'anullsrc=r=48000:cl=stereo', '-t', str(secs), '-vf', vf] + enc + [str(p)],
                       check=True)
        parts.append(p)
    lst = tmp / 'list.txt'
    lst.write_text(''.join(f"file '{p.as_posix()}'\n" for p in parts), encoding='utf-8')
    cut = tmp / 'cut.mkv'
    subprocess.run(['ffmpeg', '-y', '-v', 'error', '-f', 'concat', '-safe', '0', '-i', str(lst), '-c', 'copy', str(cut)],
                   check=True)
    dur = float(subprocess.run(['ffprobe', '-v', 'error', '-show_entries', 'format=duration', '-of', 'csv=p=0',
                                str(cut)], capture_output=True, text=True, check=True).stdout)
    music = tmp / 'music.mp3'
    with zipfile.ZipFile(GAME / 'base' / 'assets0.pk3') as z:
        music.write_bytes(z.read(MUSIC[0]))
    # game sound levelled and kept under the music bed; one limiter on the sum; the bed fades out on the end card
    fc = (f'[0:a]volume=0dB[g];'
          f'[1:a]atrim={MUSIC[1]}:{MUSIC[1] + dur},asetpts=PTS-STARTPTS,aresample=48000,aformat=channel_layouts=stereo,'
          f'loudnorm=I=-25:TP=-6:LRA=11,afade=t=in:d=0.4,afade=t=out:st={dur - 3.0:.3f}:d=3.0[m];'
          f'[g][m]amix=inputs=2:normalize=0:duration=first,volume=5dB,alimiter=limit=0.89:level=false,'
          f'aresample=48000[a]')
    final = out / f'trailer_{CUT}.mp4'
    subprocess.run(['ffmpeg', '-y', '-v', 'error', '-i', str(cut), '-i', str(music), '-filter_complex', fc, '-map',
                    '0:v', '-map', '[a]', '-c:v', 'libx264', '-crf', '18', '-preset', 'slow', '-pix_fmt', 'yuv420p',
                    '-c:a', 'aac', '-b:a', '192k', '-movflags', '+faststart', '-t', f'{dur:.3f}', str(final)],
                   check=True)
    subprocess.run(['ffmpeg', '-y', '-v', 'error', '-i', str(final), '-vf', 'fps=2,scale=320:-1,tile=8x10',
                    '-frames:v', '1', str(final.with_suffix('.jpg'))], check=True)
    print(final, f'{dur:.1f}s')


def main():
    out = Path(sys.argv[1]).resolve()
    out.mkdir(parents=True, exist_ok=True)
    if '--edit' in sys.argv:
        edit(out)
        return
    for free in ('C:\\', 'D:\\'):
        if shutil.disk_usage(free).free < 20 * 1024 ** 3:
            raise SystemExit(f'{free} has under 20 GB free')
    only = sys.argv[sys.argv.index('--render') + 1].split(',') if '--render' in sys.argv else None
    for name in [a for a in sys.argv[2:] if not a.startswith('--') and (only is None or a != ','.join(only))]:
        record_and_render(out, name, only)


if __name__ == '__main__':
    main()
