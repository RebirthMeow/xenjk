"""Capture a smooth 60fps MP4 showcase of MGR-style Blade Mode (non-cauterized bloody sword cuts).

Two isolated hidden client passes using our freshly built DLLs in wt-trailer:
  1) Record a live demo with 3 distinct cuts:
       - Diagonal 35 deg (sweeping the glowing cut plane from 0 -> 35 deg in slow-mo)
       - Horizontal 0 deg waist cut
       - Vertical 90 deg split
  2) Play back the recorded demo with xenjk's built-in ffmpeg video exporter (1280x720 60fps H.264 MP4).
"""
import os
import argparse
import shutil
import sys
import time
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[0]))  # tools/
import xenjk_paths  # noqa: E402  (the game and local folders from any worktree)

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import renderer_bench as rb  # noqa: E402


def require_free_gb(drive: str, min_gb: float = 20.0):
    free_gb = shutil.disk_usage(drive).free / (1024 ** 3)
    if free_gb < min_gb:
        raise SystemExit(f"Drive {drive} has only {free_gb:.1f} GB free (< {min_gb:.0f} GB floor)")


def run_client(exe: Path, bin_dir: Path, assets: Path, home_dir: Path, cfg_name: str, timeout: int, wait_wrote: bool = False):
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
    fg = rb.foreground_window()
    proc = rb.client_popen(args, str(bin_dir))
    t0, status = time.time(), 'timeout'
    log = home_dir / 'base' / 'qconsole.log'
    while time.time() - t0 < timeout:
        rb.hide_client_windows(proc.pid, fg)
        if proc.poll() is not None:
            status = f'exited {proc.returncode}'
            break
        if wait_wrote and int(time.time() * 4) % 4 == 0 and log.exists():
            txt = log.read_text(encoding='utf-8', errors='replace')
            if 'Wrote ' in txt and 'blademode_showcase' in txt:
                time.sleep(0.5)
                status = 'rendered'
                break
        time.sleep(0.1)
    rb.stop_client(proc)
    return status, time.time() - t0


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--build-dir', default=str(HERE.parent / 'build' / 'x64' / 'Release'))
    ap.add_argument('--map', default='mp/duel1')
    ap.add_argument('--out', default=str(HERE.parent.parent / 'blademode-test' / 'video-showcase'))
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

    w, h = a.size.split('x')
    sets = {
        'r_mode': '-1', 'r_customwidth': w, 'r_customheight': h, 'r_fullscreen': '0', 'r_noborder': '1',
        's_volume': '0.5', 's_musicvolume': '0', 'cl_motd': '0', 'net_enabled': '0', 'cl_autoRecordDemo': '0',
        'com_maxfps': str(a.fps), 'com_maxfpsMinimized': str(a.fps), 'com_maxfpsUnfocused': str(a.fps),
        'g_gametype': '0', 'cg_fov': '90', 'con_notifytime': '0',
        'cg_draw2D': '1', 'cg_drawFPS': '0', 'cg_drawTimer': '0', 'cg_drawGun': '1', 'cg_thirdPerson': '1',
        'cg_scorePlums': '0', 'g_spawnInvulnerability': '0',
        'bot_enable': '0', 'g_destroyer': '0', 'g_airship': '0',
        'g_bladeMode': '2', 'g_bladeModeScale': '0.22', 'g_bladeModeRange': '180', 'g_bladeModeDebug': '1',
        'cg_bladeModeDebug': '0', 'cg_gore': '2', 'cg_goreSaber': '1',
        'model': 'tifa',
    }
    (base_dir / 'autoexec.cfg').write_text(''.join(f'seta {k} "{v}"\n' for k, v in sets.items()), encoding='utf-8')

    def wt(n):
        return f'wait {max(1, int(n))}'

    # Pass 1: record live gameplay demo with smooth slow-mo angle sweeps and 4 mid-air slices on Stormtrooper #1
    rec = [
        f'devmap {a.map}', wt(180),
        'togglemenu', wt(20),
        'team free', wt(60),
        'notarget', 'god', 'weapon 1', wt(40),
        'npc spawn stormtrooper', wt(60),
        'g_synchronousClients 1', wt(15),
        'record blademode_showcase', wt(60),
        # Enter Blade Mode and smoothly sweep angle 0 -> +35 deg, then Cut 1 (diagonal)
        '+blademode', 'blademode_angle 0', wt(45),
        'blademode_angle 8', wt(18), 'blademode_angle 16', wt(18),
        'blademode_angle 25', wt(18), 'blademode_angle 35', wt(40),
        'blademode_cut 35', wt(75),
        # Sweep smoothly +35 -> -35 deg while halves drift in slow-mo, then Cut 2 (cross-diagonal -> 4 pieces)
        'blademode_angle 15', wt(16), 'blademode_angle 0', wt(16),
        'blademode_angle -18', wt(16), 'blademode_angle -35', wt(36),
        'blademode_cut -35', wt(75),
        # Sweep -35 -> 0 deg, then Cut 3 (horizontal -> 7-8 pieces)
        'blademode_angle -18', wt(16), 'blademode_angle 0', wt(36),
        'blademode_cut 0', wt(75),
        # Sweep 0 -> 90 deg, then Cut 4 (vertical -> 12-14 diced chunks!)
        'blademode_angle 30', wt(16), 'blademode_angle 60', wt(16), 'blademode_angle 90', wt(36),
        'blademode_cut 90', wt(75),
        # Release Blade Mode -> full-speed shower of bloody diced chunks!
        '-blademode', wt(200),
        # Bonus: clean single vertical 90-deg cleave on Stormtrooper #2
        '+back', wt(24), '-back', wt(35),
        'npc spawn stormtrooper', wt(60),
        '+blademode', 'blademode_angle 45', wt(25),
        'blademode_angle 68', wt(18), 'blademode_angle 90', wt(45),
        'blademode_cut 90', wt(75),
        '-blademode', wt(200),
        'stoprecord', 'g_synchronousClients 0', wt(20),
        'quit',
    ]
    (base_dir / 'rec.cfg').write_text('\n'.join(rec) + '\n', encoding='utf-8')

    exe = bin_dir / 'xenjk.x86_64.exe'
    for stale in list((base_dir / 'demos').glob('blademode_showcase*')) + list((base_dir / 'videos').glob('blademode_showcase*')):
        stale.unlink(missing_ok=True)
    st1, dt1 = run_client(exe, bin_dir, assets, home_dir, 'rec.cfg', timeout=180)
    print(f'Pass 1 (record demo): {st1} in {dt1:.1f}s')
    if st1 != 'exited 0':
        raise SystemExit(f'Pass 1 failed: {st1}')

    demos = list((base_dir / 'demos').glob('blademode_showcase*'))
    if not demos:
        raise SystemExit('Demo file was not created!')
    print(f'Recorded demo: {demos[0]} ({demos[0].stat().st_size // 1024} KB)')

    # Pass 2: render demo to 60fps H.264 MP4 with set cg_bladeModeDemoScale 5.0 (true 0.20x slow-mo during Blade Mode!)
    ren = [
        f'cl_aviFrameRate {a.fps}',
        'cl_videoCodec h264',
        'cl_videoGPU 1',
        'cl_videoNotify 0',
        'set cg_bladeModeDemoScale 5.0',
        'demo blademode_showcase',
        'wait 2',
        'video blademode_showcase',
    ]
    (base_dir / 'render.cfg').write_text('\n'.join(ren) + '\n', encoding='utf-8')
    st2, dt2 = run_client(exe, bin_dir, assets, home_dir, 'render.cfg', timeout=240, wait_wrote=True)
    print(f'Pass 2 (render mp4): {st2} in {dt2:.1f}s')

    vids = list((base_dir / 'videos').glob('blademode_showcase*'))
    if vids:
        dst = out / 'blademode_showcase.mp4'
        shutil.copy2(vids[0], dst)
        print(f'VIDEO: {dst} ({dst.stat().st_size / (1024*1024):.2f} MB)')
    else:
        log = base_dir / 'qconsole.log'
        print('No video found! Last 25 lines of qconsole.log:')
        if log.exists():
            for line in log.read_text(encoding='utf-8', errors='replace').splitlines()[-25:]:
                print('  ' + line[:200])


if __name__ == '__main__':
    main()
