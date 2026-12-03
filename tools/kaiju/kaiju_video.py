"""Capture a 60fps slow-mo MP4 showcase of Playable EVA Unit-01 vs Towering Heisei Godzilla
under the hovering Imperial Star Destroyer on xenjk_showcase!

Sequence:
  1) Board EVA Unit-01 (6.5x = 416u tall) far west so the gantry stays clear behind
  2) Spawn towering Heisei Godzilla (7.5x = 480u tall, curled street-blocking tail) dead-ahead facing EVA
  3) Trigger Gojira skyward roar (42 deg open jaw + atomic blue dorsal glow + lashing tail)
  4) Enter 0.20x slow-mo MGR Blade Mode -> execute 4 directional giant lightsaber slashes
     (0 deg, -35 deg, +35 deg, 90 deg) multi-slicing Heisei Godzilla into tumbling glowing bloody chunks!
  5) Export 1280x720 60fps H.264 MP4 with cg_bladeModeDemoScale 5.0 + contact sheet.
"""
import argparse
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # tools/
import xenjk_paths  # noqa: E402  (the game and local folders from any worktree)

HERE = Path(__file__).resolve().parent
TOOLS = HERE.parent
sys.path.insert(0, str(TOOLS))
import renderer_bench as rb  # noqa: E402


def require_free_gb(drive: str, min_gb: float = 20.0):
    free_gb = shutil.disk_usage(drive).free / (1024 ** 3)
    if free_gb < min_gb:
        raise SystemExit(f"Drive {drive} has only {free_gb:.1f} GB free (< {min_gb:.0f} GB floor)")


def run_client(exe: Path, bin_dir: Path, assets: Path, home_dir: Path, cfg_name: str,
               timeout: int, wait_wrote: bool = False):
    args = [
        str(exe),
        '+set', 'fs_basepath', str(assets),
        '+set', 'fs_homepath', str(home_dir),
        '+set', 'fs_game', 'base',
        '+set', 'logfile', '2',
        '+set', 'sv_cheats', '1',
        '+set', 'cl_renderer', 'rd-vulkan',
        '+set', 'xenjk_renderer', 'rd-vulkan',
        '+set', 'net_ip', '127.0.0.1',
        '+set', 'in_mouse', '0',
        '+set', 'in_nograb', '1',
        '+exec', cfg_name,
    ]
    old_drv = os.environ.get('SDL_AUDIODRIVER')
    os.environ['SDL_AUDIODRIVER'] = 'dummy'
    fg = rb.foreground_window()
    try:
        proc = rb.client_popen(args, str(bin_dir))
    finally:
        if old_drv is None:
            os.environ.pop('SDL_AUDIODRIVER', None)
        else:
            os.environ['SDL_AUDIODRIVER'] = old_drv

    t0, status = time.time(), 'timeout'
    log = home_dir / 'base' / 'qconsole.log'
    while time.time() - t0 < timeout:
        rb.hide_client_windows(proc.pid, fg)
        if proc.poll() is not None:
            status = f'exited {proc.returncode}'
            break
        if wait_wrote and int(time.time() * 4) % 4 == 0 and log.exists():
            txt = log.read_text(encoding='utf-8', errors='replace')
            if 'Wrote ' in txt and 'eva_vs_gojira' in txt:
                time.sleep(0.5)
                status = 'rendered'
                break
        time.sleep(0.1)
    rb.stop_client(proc)
    return status, time.time() - t0


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--build-dir', default=str(TOOLS.parent / 'build' / 'x64' / 'Release'))
    ap.add_argument('--eva-pk3', default=str(TOOLS.parent.parent / 'eva-pack' / 'zz_eva_unit01.pk3'))
    ap.add_argument('--kaiju-pk3', default=str(TOOLS.parent.parent / 'kaiju-pack' / 'zz_kaiju_heisei.pk3'))
    ap.add_argument('--map', default='xenjk_showcase')
    ap.add_argument('--eva-scale', type=float, default=6.5)
    ap.add_argument('--kaiju-scale', type=float, default=7.5)
    ap.add_argument('--out', default=str(TOOLS.parent.parent / 'kaiju-test' / 'video-vs-eva'))
    ap.add_argument('--size', default='1280x720')
    ap.add_argument('--fps', type=int, default=60)
    a = ap.parse_args(argv)

    require_free_gb('C:\\')
    require_free_gb('D:\\')

    build = Path(a.build_dir).resolve()
    assets = xenjk_paths.gamedata()
    out = Path(a.out).resolve()
    bin_dir = out / 'bin64'
    home_dir = out / 'home'
    base_dir = home_dir / 'base'
    bin_dir.mkdir(parents=True, exist_ok=True)
    base_dir.mkdir(parents=True, exist_ok=True)

    shutil.copy2(assets / 'bin64' / 'xenjk.x86_64.exe', bin_dir / 'xenjk.x86_64.exe')
    shutil.copy2(assets / 'bin64' / 'SDL2.dll', bin_dir / 'SDL2.dll')
    shutil.copy2(build / 'rd-vulkan_x86_64.dll', bin_dir / 'rd-vulkan_x86_64.dll')
    shutil.copy2(build / 'jampgamex86_64.dll', base_dir / 'jampgamex86_64.dll')
    shutil.copy2(build / 'cgamex86_64.dll', base_dir / 'cgamex86_64.dll')
    shutil.copy2(Path(a.eva_pk3).resolve(), base_dir / 'zz_eva_unit01.pk3')
    shutil.copy2(Path(a.kaiju_pk3).resolve(), base_dir / 'zz_kaiju_heisei.pk3')

    for sub in ('demos', 'videos'):
        d = base_dir / sub
        if d.exists():
            shutil.rmtree(d, ignore_errors=True)

    w, h = a.size.split('x')
    sets = {
        'r_mode': '-1', 'r_customwidth': w, 'r_customheight': h, 'r_fullscreen': '0', 'r_noborder': '1',
        's_volume': '0.8', 's_musicvolume': '0', 's_muteWhenMinimized': '0',
        'cl_motd': '0', 'net_enabled': '0', 'cl_autoRecordDemo': '0',
        'com_maxfps': str(a.fps), 'com_maxfpsMinimized': str(a.fps), 'com_maxfpsUnfocused': str(a.fps),
        'g_gametype': '0', 'cg_fov': '90', 'con_notifytime': '0',
        'cg_draw2D': '1', 'cg_drawFPS': '0', 'cg_drawTimer': '0', 'cg_drawGun': '1', 'cg_thirdPerson': '1',
        'cg_scorePlums': '0', 'g_spawnInvulnerability': '0',
        'bot_enable': '0', 'g_destroyer': '-11500 0 2200 0', 'g_airship': '0',
        'g_evaScale': f'{a.eva_scale:.1f}', 'cg_evaCockpitCutin': '1', 'cg_evaSaberColor': '1',
        'g_kaijuScale': f'{a.kaiju_scale:.1f}',
        'g_bladeMode': '1', 'g_bladeModeScale': '0.20', 'g_bladeModeRange': '220', 'g_bladeModeDebug': '1',
        'cg_bladeModeDebug': '1', 'cg_gore': '2', 'cg_goreSaber': '1',
        'model': 'tifa',
    }
    (base_dir / 'autoexec.cfg').write_text(''.join(f'seta {k} "{v}"\n' for k, v in sets.items()), encoding='utf-8')

    def wt(n):
        return f'wait {max(1, int(n))}'

    rec = [
        f'devmap {a.map}', wt(220),
        'togglemenu', wt(20),
        'team free', wt(60),
        'notarget', 'god', 'weapon 1', wt(30),
        # Board EVA far to the west (-800) so the NERV gantry stays behind the camera
        'setviewpos -800 0 40 180', wt(25),
        f'eva {a.eva_scale:.1f}', wt(50),
        '+use', wt(15), '-use',
        wt(820),
        # Position EVA at X=-210 facing EAST (0) and spawn towering Heisei Gojira (7.5x, street-blocking tail) ~330u ahead!
        'setviewpos -210 0 40 0', wt(25),
        f'kaiju {a.kaiju_scale:.1f} block', wt(35),
        '+lookdown', wt(4), '-lookdown', wt(15),
        'g_synchronousClients 1', wt(10),
        'record eva_vs_gojira', wt(45),
        # Trigger Gojira skyward roar + atomic-blue dorsal fin flare!
        'kaiju_roar', wt(110),
        # Enter 0.20x slow-mo MGR Blade Mode -> 4 directional giant lightsaber cleaves through Heisei Gojira!
        '+blademode', 'blademode_angle 0', wt(50),
        'blademode_cut 0', wt(100),
        'blademode_angle -18', wt(12), 'blademode_angle -35', wt(38),
        'blademode_cut -35', wt(100),
        'blademode_angle 0', wt(12), 'blademode_angle 35', wt(38),
        'blademode_cut 35', wt(100),
        'blademode_angle 65', wt(12), 'blademode_angle 90', wt(38),
        'blademode_cut 90', wt(100),
        '-blademode', wt(200),
        'stoprecord', 'g_synchronousClients 0', wt(20),
        'quit',
    ]
    (base_dir / 'record.cfg').write_text('\n'.join(rec) + '\n', encoding='utf-8')
    st1, dt1 = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'record.cfg', timeout=160)
    print(f'Pass 1 (record demo): {st1} in {dt1:.1f}s')
    if (base_dir / 'qconsole.log').exists():
        shutil.copy2(base_dir / 'qconsole.log', out / 'pass1.log')

    demos = sorted((base_dir / 'demos').glob('eva_vs_gojira*.dm_26'))
    if not demos:
        raise SystemExit('No recorded demo found!')
    demo_name = demos[-1].name
    print(f'Recorded demo: {demo_name} ({demos[-1].stat().st_size} bytes)')
    for line in (out / 'pass1.log').read_text(encoding='utf-8', errors='replace').splitlines():
        if any(k in line for k in ('Gojira', 'BLADEMODE', 'CG_BladeMode', 'EVA')):
            print('  [pass1]', line)

    ren = [
        'seta cl_videoCodec h264',
        'seta cl_videoGPU 1',
        'seta cl_aviFrameRate 60',
        'seta cg_bladeModeDemoScale 5.0',
        f'demo {demo_name}',
        'wait 6',
        'video eva_vs_gojira',
    ]
    (base_dir / 'render.cfg').write_text('\n'.join(ren) + '\n', encoding='utf-8')
    st2, dt2 = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'render.cfg',
                          timeout=240, wait_wrote=True)
    print(f'Pass 2 (render H.264): {st2} in {dt2:.1f}s')
    if (base_dir / 'qconsole.log').exists():
        shutil.copy2(base_dir / 'qconsole.log', out / 'pass2.log')

    vids = sorted((base_dir / 'videos').glob('eva_vs_gojira*.*'))
    if not vids:
        raise SystemExit('No rendered video found!')
    src_vid = vids[-1]
    mp4 = out / 'eva_vs_gojira.mp4'
    shutil.copy2(src_vid, mp4)
    dur = subprocess.check_output([
        'ffprobe', '-v', 'error', '-show_entries', 'format=duration',
        '-of', 'default=noprint_wrappers=1:nokey=1', str(mp4)
    ]).decode().strip()
    print(f'Final MP4: {mp4} ({mp4.stat().st_size // 1024} KB, {dur}s)')

    sheet = out / 'video_sheet.jpg'
    subprocess.run([
        'ffmpeg', '-y', '-i', str(mp4),
        '-vf', 'fps=1.5,scale=480:-1,tile=4x4',
        '-frames:v', '1', '-q:v', '3', str(sheet),
    ], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    print(f'Contact sheet: {sheet}')


if __name__ == '__main__':
    main()
