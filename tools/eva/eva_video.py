"""Capture a smooth 60fps MP4 showcase of Playable EVA Unit-01 + choreographed +use boarding sequence.

Two isolated hidden client passes using freshly built DLLs in wt-trailer and zz_eva_unit01.pk3:
  1) Record live demo: Tifa approaches dormant EVA Unit-01 -> +use ->
     Beat A (Entry Plug slide + pilot leap-in) ->
     Beat B (NERV Entry Plug cockpit cut-in with seated Tifa + LCL HUD) ->
     Beat C (EVA stand-up activation + eyes/stripes flare + giant lightsaber ignition) ->
     Full playable EVA stride & giant lightsaber swings!
  2) Render recorded demo via xenjk's built-in ffmpeg video exporter (1280x720 60fps H.264 MP4)
     + generate a contact sheet JPG for visual inspection.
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
    # Keep speaker audio silent while still letting OpenJK mix SFX into AVI if enabled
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
            if 'Wrote ' in txt and 'eva_showcase' in txt:
                time.sleep(0.5)
                status = 'rendered'
                break
        time.sleep(0.1)
    rb.stop_client(proc)
    return status, time.time() - t0


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--build-dir', default=str(TOOLS.parent / 'build' / 'x64' / 'Release'))
    ap.add_argument('--pk3', default=str(TOOLS.parent.parent / 'eva-pack' / 'zz_eva_unit01.pk3'))
    ap.add_argument('--map', default='mp/siege_desert')
    ap.add_argument('--viewpos', default='750 -350 -60 180')
    ap.add_argument('--scale', type=float, default=6.5)
    ap.add_argument('--out', default=str(TOOLS.parent.parent / 'eva-test' / 'video-showcase'))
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
    shutil.copy2(Path(a.pk3).resolve(), base_dir / 'zz_eva_unit01.pk3')

    # Clean stale demos/videos from prior runs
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
        'bot_enable': '0', 'g_destroyer': '0', 'g_airship': '0',
        'g_evaScale': f'{a.scale:.1f}', 'cg_evaCockpitCutin': '1', 'cg_evaSaberColor': '1',
        'model': 'tifa',
    }
    (base_dir / 'autoexec.cfg').write_text(''.join(f'seta {k} "{v}"\n' for k, v in sets.items()), encoding='utf-8')

    def wt(n):
        return f'wait {max(1, int(n))}'

    # Pass 1: record live gameplay demo of full EVA Unit-01 sequence
    rec = [
        f'devmap {a.map}', wt(220),
        'togglemenu', wt(20),
        'team free', wt(60),
        'notarget', 'god', 'weapon 1', wt(30),
    ]
    if a.viewpos:
        rec += [f'setviewpos {a.viewpos}', wt(30)]
    rec += [
        f'eva {a.scale:.1f}', wt(60),
        'g_synchronousClients 1', wt(15),
        'record eva_showcase', wt(110),
        # Trigger real +use boarding sequence!
        '+use', wt(15), '-use',
        # Wait through Beat A (1.85s) + Beat B (1.70s) + Beat C (2.50s) = 6.05s (~580 client frames w/ sync)
        wt(680),
        # Now piloting EVA Unit-01! Stride forward + giant lightsaber combo swings!
        '+forward', wt(140),
        '+attack', wt(25), '-attack', wt(75),
        '+attack', wt(25), '-attack', wt(75),
        '-forward', wt(30),
        '+attack', wt(25), '-attack', wt(110),
        'stoprecord', wt(30),
        'quit',
    ]
    (base_dir / 'record.cfg').write_text('\n'.join(rec) + '\n', encoding='utf-8')
    st1, dt1 = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'record.cfg', timeout=120)
    print(f'Pass 1 (record demo): {st1} in {dt1:.1f}s')
    if (base_dir / 'qconsole.log').exists():
        shutil.copy2(base_dir / 'qconsole.log', out / 'pass1.log')

    demo_files = list((base_dir / 'demos').glob('eva_showcase.*')) if (base_dir / 'demos').exists() else []
    if not demo_files:
        log_txt = (base_dir / 'qconsole.log').read_text(encoding='utf-8', errors='replace') if (base_dir / 'qconsole.log').exists() else ''
        print('No demo file recorded! Tail of log:\n' + '\n'.join(log_txt.splitlines()[-30:]))
        raise SystemExit(1)
    demo = demo_files[0]
    print(f'Recorded demo: {demo.name} ({demo.stat().st_size} bytes)')

    # Pass 2: render demo cleanly at 60 fps 1280x720 MP4
    rend = [
        'set cg_draw2D 1',
        'set cg_drawFPS 0',
        'set cg_drawTimer 0',
        'set cg_scorePlums 0',
        'set cg_evaCockpitCutin 1',
        'set cg_evaSaberColor 1',
        f'set cl_aviFrameRate {a.fps}',
        'set cl_aviMotionJpeg 1',
        f'demo {demo.stem}',
        'wait 10',
        'video eva_showcase',
    ]
    (base_dir / 'render.cfg').write_text('\n'.join(rend) + '\n', encoding='utf-8')
    st2, dt2 = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'render.cfg',
                          timeout=180, wait_wrote=True)
    print(f'Pass 2 (render AVI): {st2} in {dt2:.1f}s')

    vids = list((base_dir / 'videos').glob('eva_showcase*')) if (base_dir / 'videos').exists() else []
    if not vids:
        log_txt = (base_dir / 'qconsole.log').read_text(encoding='utf-8', errors='replace') if (base_dir / 'qconsole.log').exists() else ''
        print('No video file written! Tail of log:\n' + '\n'.join(log_txt.splitlines()[-30:]))
        raise SystemExit(1)

    raw_vid = sorted(vids, key=lambda p: p.stat().st_size, reverse=True)[0]
    mp4 = out / 'eva_showcase.mp4'
    subprocess.run([
        'ffmpeg', '-y', '-v', 'error', '-i', str(raw_vid),
        '-c:v', 'libx264', '-preset', 'medium', '-crf', '18', '-pix_fmt', 'yuv420p',
        '-c:a', 'aac', '-b:a', '192k',
        '-movflags', '+faststart',
        str(mp4),
    ], check=True)

    # Probe duration and build a 4x3 contact sheet for immediate visual verification
    dur = subprocess.check_output([
        'ffprobe', '-v', 'error', '-show_entries', 'format=duration', '-of', 'csv=p=0', str(mp4)
    ], text=True).strip()
    sheet = out / 'video_sheet.jpg'
    subprocess.run([
        'ffmpeg', '-y', '-v', 'error', '-i', str(mp4),
        '-vf', 'fps=1.0,scale=480:-1,tile=4x3', '-frames:v', '1', str(sheet),
    ], check=True)
    print(f'Final MP4: {mp4} ({mp4.stat().st_size // 1024} KB, {dur}s)')
    print(f'Contact sheet: {sheet}')


if __name__ == '__main__':
    main()
