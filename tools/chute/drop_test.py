"""Scripted parachute drop in the installed 64-bit client (hidden, muted, private homepath, localhost only).

    python -I tools/chute/drop_test.py --dll CGAME.dll --dll GAME.dll --pk3 zz_xenjk_chute.pk3 [--map w3_city] [--out DIR]

Boards the airship (/airship), jumps off the ramp, falls, opens the chute, flies it down, lands. Screenshots at each
stage and a 'chute' line in the log every second (cg_chuteDebug: flags, origin, velocity) so the run proves the
player moved. Nothing is installed: modules and the pack are staged in the run's own home.
"""
import os
import argparse
import shutil
import sys
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # tools/
import xenjk_paths  # noqa: E402  (the game and local folders from any worktree)

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
import renderer_bench as rb  # noqa: E402

# Play_Beauclair.bat's map-load settings
BEAUCLAIR = ['r_sceneTerrainPush 1', 'r_sceneLodBias 2', 'r_sceneSpecAA 0.18', 'r_sceneVrs "150 150 150"',
             'r_sceneHideBand 8', 'r_sceneTreeWindShadows 2', 'r_sceneShadowNearReach 800', 'r_sceneCycle 0']


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--dll', action='append', default=[])
    ap.add_argument('--pk3', action='append', default=[])
    ap.add_argument('--map', default='w3_city')
    ap.add_argument('--out', default=None)
    ap.add_argument('--size', default='1280x720')
    ap.add_argument('--fps', type=int, default=60)
    ap.add_argument('--timeout', type=int, default=600)
    ap.add_argument('--wait-scale', type=float, default=1.0,
                    help='waits per planned second x fps (a hidden client ran ~1.8x the waits per second, 2026-11-26)')
    ap.add_argument('--set', action='append', default=[], help='console line run after joining')
    ap.add_argument('--script', default='drop', help='drop (airship) or skydive (/skydive from a spawn)')
    ap.add_argument('--at', action='append', default=[], help='swing: "x y z yaw" start points (setviewpos)')
    ap.add_argument('--render', help='play demos/RENDER from the --out home and write videos/RENDER.mp4 (30 fps)')
    a = ap.parse_args(argv)
    out = Path(a.out or Path('.codex-research') / 'chute-20261126' / ('drop-' + time.strftime('%H%M%S'))).resolve()
    base = out / 'home' / 'base'
    base.mkdir(parents=True, exist_ok=True)
    for p in a.dll + a.pk3:
        shutil.copy2(p, base / Path(p).name)
    w, h = a.size.split('x')
    sets = {'r_mode': '-1', 'r_customwidth': w, 'r_customheight': h, 'r_fullscreen': '0', 'r_noborder': '1',
            's_volume': '0', 's_musicvolume': '0', 'cl_motd': '0', 'net_enabled': '0', 'cl_autoRecordDemo': '0',
            'com_maxfps': str(a.fps), 'com_maxfpsMinimized': str(a.fps), 'com_maxfpsUnfocused': str(a.fps), 'r_screenshotJpegQuality': '90', 'g_gametype': '0', 'cg_fov': '95',
            'con_notifytime': '0', 'cg_draw2D': '0', 'g_spawnInvulnerability': '0', 'cg_chuteDebug': '1000',
            'g_airship': '0' if a.script in ('destroyer', 'film', 'deck') else 'auto', 'bot_enable': '0',
            'g_destroyer': 'auto' if a.script in ('destroyer', 'film', 'deck') else '0'}
    (base / 'autoexec.cfg').write_text(''.join('seta %s "%s"\n' % kv for kv in sets.items()), encoding='utf-8')
    F = a.fps

    def secs(s):
        return 'wait %d' % max(1, round(s * F * a.wait_scale))

    L = ['devmap %s' % a.map, secs(40), 'togglemenu', secs(1), 'team free', secs(4), 'weapon 3', secs(1), *a.set]
    if a.script == 'drop':
        L += ['airship', secs(3), 'screenshot c00_aboard', secs(1.5), 'screenshot c01_aboard_b', secs(1)]
        L += ['+moveup', secs(0.1), '-moveup', secs(0.6), 'screenshot c02_jump',
              'cl_yawspeed 180', '+left', secs(1.0), '-left', 'cl_pitchspeed 60', '+lookup', secs(0.5), '-lookup',
              secs(0.3), 'screenshot c03_ship', '+lookdown', secs(0.5), '-lookdown', '+right', secs(1.0), '-right',
              secs(0.3), 'screenshot c04_freefall', 'cl_yawspeed 140', 'cl_pitchspeed 140']
    elif a.script == 'swing':  # run, jump, hold Use (web) and W through chained swings; then let go and land
        L += ['cg_chuteDebug 250']
        for i, at in enumerate(a.at or ['']):
            if at:
                L += ['echo SWING at %s' % at, 'setviewpos %s' % at, secs(1.5)]
            L += ['+forward', secs(0.6), '+moveup', secs(0.1), '-moveup', secs(0.15), '+use']
            L += [x for k in range(8) for x in (secs(0.6), 'screenshot p%d_s%02d' % (i, k))]
            L += ['+moveup', secs(0.1), '-moveup', secs(0.5), 'screenshot p%d_s08_launch' % i, secs(1.0), '-use',
                  secs(1.2), 'screenshot p%d_s09_released' % i, secs(2.0), '-forward', 'screenshot p%d_s10_end' % i,
                  secs(1)]
        L += ['echo DROP done', secs(0.5), 'quit']
    elif a.script == 'destroyer':  # on the bow deck; look back at the ship, run off the tip, skydive, auto-open, land
        L += ['cg_chuteDebug 500', 'destroyer', secs(2), 'screenshot d00_deck', 'cl_yawspeed 90',
              '+left', secs(2.0), '-left', secs(0.3), 'screenshot d01_tower', '+right', secs(2.0), '-right', secs(0.3),
              'screenshot d02_bow', '+forward']
        L += [x for k in range(3, 11) for x in (secs(2.5), 'screenshot d%02d' % k)]
        L += [x for k in range(11, 24) for x in (secs(2.0), 'screenshot d%02d' % k)]
        L += ['-forward', secs(3), 'screenshot d24_end', 'echo DROP done', secs(0.5), 'quit']
    elif a.script == 'deck':   # the bow deck sideways: off the centre ridge to one side and back up over it
        L += ['cg_chuteDebug 250', 'destroyer', secs(2), 'screenshot k00_ridge', '+moveleft', secs(3), '-moveleft',
              'screenshot k01_left', '+moveright', secs(6), '-moveright', 'screenshot k02_right', '+moveleft', secs(3),
              '-moveleft', 'screenshot k03_back', 'cl_yawspeed 90', '+left', secs(1), '-left', 'screenshot k04_side',
              secs(1), 'echo DROP done', secs(0.5), 'quit']
    elif a.script == 'film':  # one take for a video (recorded as demos/film): the destroyer drop, then two swings
        L += ['cg_chuteDebug 1000', 'g_synchronousClients 1', secs(0.5), 'destroyer', secs(1), 'record film', secs(2),
              'cl_yawspeed 60', '+left', secs(3), '-left', secs(1.5), '+right', secs(3), '-right', secs(0.8),
              '+forward', secs(21), '-forward', secs(3), 'cl_yawspeed 30', '+left', secs(2), '-left', secs(14)]
        for at in ('-2136 2647 3365 180', '409 74 3530 0', '1640 2650 3235 180'):
            L += ['setviewpos %s' % at, secs(1.2), '+forward', secs(0.6), '+moveup', secs(0.1), '-moveup', secs(0.15),
                  '+use', secs(5), '+moveup', secs(0.1), '-moveup', secs(1.4), '-use', secs(2.5), '-forward', secs(1)]
        L += ['stoprecord', 'g_synchronousClients 0', secs(1), 'echo DROP done', secs(0.5), 'quit']
    elif a.script == 'auto':   # no Jump: the chute must open by itself (autoDeploy) and land the rider
        L += ['skydive 6000', secs(1.5), 'screenshot a00_freefall']
        L += [x for k in range(1, 12) for x in (secs(2), 'screenshot a%02d' % k)]
        L += [secs(3), 'echo DROP done', secs(0.5), 'quit']
    else:
        L += ['skydive 9000', secs(2), 'screenshot c04_freefall', secs(1)]
    if a.render:
        L = ['cl_aviFrameRate 30', 'cl_videoCodec h264', 'cl_videoGPU 1', 'cl_videoNotify 0', 'nextdemo quit',
             'demo %s' % a.render, 'wait 2', 'video %s' % a.render]
    elif a.script not in ('auto', 'swing', 'destroyer', 'film', 'deck'):
        L += ['+moveup', secs(0.1), '-moveup', secs(0.25), 'screenshot c05_opening', secs(0.3), 'screenshot c06_opening_b',
          secs(1.5), 'screenshot c07_open', secs(1.5), 'screenshot c08_open_b', 'cl_yawspeed 50', '+left', secs(1.2),
          'screenshot c09_turn', secs(0.8), '-left', 'cl_yawspeed 140', '+forward', secs(2), 'screenshot c10_fast',
          secs(1), '-forward', '+back', secs(2), 'screenshot c11_brake', '-back', secs(20), 'screenshot c12_landed',
          secs(1), 'echo DROP done', secs(0.5), 'quit']
    (base / 'drop.cfg').write_text('\n'.join(L) + '\n', encoding='utf-8')

    if not rb.ASSETS.exists():   # a worktree has no game_directory junction; the game lives on C: (2026-11-25)
        rb.ASSETS = xenjk_paths.gamedata()
    exe, cwd = rb.ASSETS / 'bin64' / 'xenjk.x86_64.exe', rb.ASSETS / 'bin64'
    args = [str(exe), '+set', 'fs_basepath', str(rb.ASSETS), '+set', 'fs_homepath', str(out / 'home'),
            '+set', 'fs_game', 'base', '+set', 'logfile', '2', '+set', 'sv_cheats', '1', '+set', 'cl_renderer',
            'rd-vulkan', '+set', 'net_ip', '127.0.0.1', '+set', 'in_mouse', '0', '+set', 'in_nograb', '1']
    if a.map.startswith('w3_city'):
        for s in BEAUCLAIR:
            k, v = s.split(' ', 1)
            args += ['+set', k, v.strip('"')]
    args += ['+exec', 'drop.cfg']
    fg = rb.foreground_window()
    proc = rb.client_popen(args, str(cwd))
    t0, status = time.time(), 'timeout'
    while time.time() - t0 < a.timeout:
        rb.hide_client_windows(proc.pid, fg)
        if proc.poll() is not None:
            status = 'exited %d' % proc.returncode
            break
        if a.render and int(time.time() * 10) % 20 == 0:   # the demo ended and the file is written: the menu stays up
            log = base / 'qconsole.log'
            if log.exists() and ('Wrote ' in log.read_text(encoding='utf-8', errors='replace').split('demo ' + a.render)[-1]):
                status = 'rendered'
                break
        time.sleep(0.1)
    rb.stop_client(proc)
    shots = sorted(p for p in (base / 'screenshots').glob('*') if p.suffix in ('.jpg', '.png', '.tga'))
    print('%s after %.0f s, %d screenshots in %s' % (status, time.time() - t0, len(shots), base / 'screenshots'))
    if shots:
        from PIL import Image
        tw, th = 480, int(480 * int(h) / int(w))
        thumbs = [Image.open(p).convert('RGB').resize((tw, th)) for p in shots]
        cols = 3
        sheet = Image.new('RGB', (tw * cols, th * ((len(thumbs) + cols - 1) // cols)))
        for i, t in enumerate(thumbs):
            sheet.paste(t, ((i % cols) * tw, (i // cols) * th))
        sheet.save(out / 'sheet.jpg', quality=88)
        print('sheet: %s' % (out / 'sheet.jpg'))
    log = base / 'qconsole.log'
    if log.exists():
        for line in log.read_text(encoding='utf-8', errors='replace').splitlines():
            if line.startswith(('chute', 'Airship')) or 'ERROR' in line or 'chute' in line.lower():
                print('  ' + line[:200])


if __name__ == '__main__':
    main()
