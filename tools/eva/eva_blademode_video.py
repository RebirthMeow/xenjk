"""Capture a 60fps slow-mo MP4 showcase of Playable EVA Unit-01 using MGR Blade Mode
to multi-slice a giant Mutant Rancor into tumbling bloody chunks mid-air!

Two isolated hidden client passes:
  1) Record live gameplay demo:
     - Spawn a giant Mutant Rancor in the sunlit desert flats of mp/siege_desert
     - Board EVA Unit-01 (6.5x) -> start recording at Beat C wake-up rise + giant neon-green saber ignition
     - Stride forward facing the giant Mutant Rancor
     - Enter MGR Blade Mode (+blademode) -> 0.20x slow-mo + towering glowing orange aim plane
     - Execute 4 multi-angle giant lightsaber cuts (+32 deg -> -35 deg -> 0 deg -> 90 deg)
       splitting the Mutant Rancor into tumbling bloody chunks mid-air!
     - Release Blade Mode -> chunks rain down onto the desert floor in pools of blood!
  2) Render recorded demo via xenjk's built-in ffmpeg exporter at 1280x720 60fps H.264 MP4
     with cg_bladeModeDemoScale 5.0 (true smooth 0.20x slow-mo!) + full muxed audio + contact sheet.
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
            if 'Wrote ' in txt and 'eva_blademode' in txt:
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
    ap.add_argument('--map', default='xenjk_showcase')
    ap.add_argument('--scale', type=float, default=6.5)
    ap.add_argument('--out', default=str(TOOLS.parent.parent / 'eva-test' / 'video-blademode'))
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
        'g_evaScale': f'{a.scale:.1f}', 'cg_evaCockpitCutin': '1', 'cg_evaSaberColor': '1',
        'g_bladeMode': '1', 'g_bladeModeScale': '0.20', 'g_bladeModeRange': '180', 'g_bladeModeDebug': '1',
        'cg_bladeModeDebug': '1', 'cg_gore': '2', 'cg_goreSaber': '1',
        'model': 'tifa',
    }
    (base_dir / 'autoexec.cfg').write_text(''.join(f'seta {k} "{v}"\n' for k, v in sets.items()), encoding='utf-8')

    def wt(n):
        return f'wait {max(1, int(n))}'

    # Pass 1: Board EVA Unit-01 -> stride into sunlit desert flats -> spawn giant Mutant Rancor dead-ahead ->
    # enter 0.20x slow-mo MGR Blade Mode -> 4 multi-angle giant neon-green lightsaber slices!
    rec = [
        f'devmap {a.map}', wt(220),
        'togglemenu', wt(20),
        'team free', wt(60),
        'notarget', 'god', 'weapon 1', wt(30),
        # Spawn EVA Unit-01 far to the west (-700) so the parked NERV gantry stays completely behind the camera during combat!
        'setviewpos -700 0 40 180', wt(25),
        f'eva {a.scale:.1f}', wt(50),
        # Board EVA Unit-01 (+use -> wait fully through Beat A 2.2s + Beat B 2.1s + Beat C 2.2s into EVA_PHASE_PILOT!)
        '+use', wt(15), '-use',
        wt(820),
        # Spawn a GIANT Mutant Rancor facing WEST (180) straight at EVA (~X=+110)!
        'setviewpos 250 0 40 180', wt(25),
        'npc spawn mutant_rancor', wt(25),
        # Position EVA ~325 units west facing straight EAST (0) — sweet-spot giant lightsaber reach (357u tip) so EVA's
        # forward lunge never clips into the Mutant Rancor while every directional slash cleaves cleanly across its chest!
        'setviewpos -205 0 40 0', wt(25),
        '+lookdown', wt(5), '-lookdown', wt(15),
        'g_synchronousClients 1', wt(10),
        'record eva_blademode', wt(45),
        # Enter MGR Blade Mode (0.20x slow-mo + glowing ORANGE aim plane + EVA crouched sword-ready stance!)
        # Cut 1: 0 deg HORIZONTAL sweep -> EVA_CLIP_ATTACK1 (L->R level broadsword arc!)
        '+blademode', 'blademode_angle 0', wt(55),
        'blademode_cut 0', wt(105),
        # Cut 2: -35 deg DIAGONAL (\) -> EVA_CLIP_ATTACK_DIAG_DOWN (top-left to bottom-right downward slash!)
        'blademode_angle -12', wt(14), 'blademode_angle -24', wt(14), 'blademode_angle -35', wt(42),
        'blademode_cut -35', wt(105),
        # Cut 3: +35 deg DIAGONAL (/) -> EVA_CLIP_ATTACK_DIAG_UP (sweeping upward diagonal slash!)
        'blademode_angle -10', wt(14), 'blademode_angle 14', wt(14), 'blademode_angle 35', wt(42),
        'blademode_cut 35', wt(105),
        # Cut 4: 90 deg VERTICAL (|) -> EVA_CLIP_ATTACK_VERT (massive overhead straight-down cleave!)
        'blademode_angle 55', wt(14), 'blademode_angle 75', wt(14), 'blademode_angle 90', wt(42),
        'blademode_cut 90', wt(105),
        # Release Blade Mode -> full-speed shower of bloody Mutant Rancor chunks across the open field!
        '-blademode', wt(220),
        'stoprecord', 'g_synchronousClients 0', wt(20),
        'quit',
    ]
    (base_dir / 'record.cfg').write_text('\n'.join(rec) + '\n', encoding='utf-8')
    st1, dt1 = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'record.cfg', timeout=150)
    print(f'Pass 1 (record demo): {st1} in {dt1:.1f}s')
    if (base_dir / 'qconsole.log').exists():
        shutil.copy2(base_dir / 'qconsole.log', out / 'pass1.log')

    demo_files = list((base_dir / 'demos').glob('eva_blademode.*')) if (base_dir / 'demos').exists() else []
    if not demo_files:
        log_txt = (base_dir / 'qconsole.log').read_text(encoding='utf-8', errors='replace') if (base_dir / 'qconsole.log').exists() else ''
        print('No demo file recorded! Tail of log:\n' + '\n'.join(log_txt.splitlines()[-30:]))
        raise SystemExit(1)
    demo = demo_files[0]
    print(f'Recorded demo: {demo.name} ({demo.stat().st_size} bytes)')

    # Print BLADEMODE SLICE debug hits from pass1.log so we immediately confirm real hits!
    p1 = (out / 'pass1.log').read_text(encoding='utf-8', errors='replace')
    for line in p1.splitlines():
        if 'BLADEMODE' in line or 'multi-sliced' in line or 'rancor' in line.lower() or 'Spawned EVA' in line:
            print('  [pass1]', line)

    # Pass 2: render demo at 60fps 1280x720 with cl_videoCodec h264 + cg_bladeModeDemoScale 5.0 (true smooth 0.20x slow-mo!)
    rend = [
        'set cg_draw2D 1',
        'set cg_drawFPS 0',
        'set cg_drawTimer 0',
        'set cg_scorePlums 0',
        'set cg_evaCockpitCutin 1',
        'set cg_evaSaberColor 1',
        'set cg_bladeModeDebug 0',
        'set cg_bladeModeDemoScale 5.0',
        f'cl_aviFrameRate {a.fps}',
        'cl_videoCodec h264',
        'cl_videoGPU 1',
        'cl_videoNotify 0',
        f'demo {demo.stem}',
        'wait 2',
        'video eva_blademode',
    ]
    (base_dir / 'render.cfg').write_text('\n'.join(rend) + '\n', encoding='utf-8')
    st2, dt2 = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'render.cfg',
                          timeout=240, wait_wrote=True)
    print(f'Pass 2 (render H.264): {st2} in {dt2:.1f}s')

    vids = list((base_dir / 'videos').glob('eva_blademode*')) if (base_dir / 'videos').exists() else []
    if not vids:
        log_txt = (base_dir / 'qconsole.log').read_text(encoding='utf-8', errors='replace') if (base_dir / 'qconsole.log').exists() else ''
        print('No video file written! Tail of log:\n' + '\n'.join(log_txt.splitlines()[-30:]))
        raise SystemExit(1)

    raw_vid = sorted(vids, key=lambda p: p.stat().st_size, reverse=True)[0]
    mp4 = out / 'eva_blademode.mp4'
    if raw_vid.suffix.lower() == '.mp4':
        shutil.copy2(raw_vid, mp4)
    else:
        subprocess.run([
            'ffmpeg', '-y', '-v', 'error', '-i', str(raw_vid),
            '-c:v', 'libx264', '-preset', 'medium', '-crf', '18', '-pix_fmt', 'yuv420p',
            '-c:a', 'aac', '-b:a', '192k',
            '-movflags', '+faststart',
            str(mp4),
        ], check=True)

    dur = subprocess.check_output([
        'ffprobe', '-v', 'error', '-show_entries', 'format=duration', '-of', 'csv=p=0', str(mp4)
    ], text=True).strip()
    sheet = out / 'video_sheet.jpg'
    dur_f = float(dur) if dur else 12.0
    fps_sheet = max(0.5, 11.5 / max(dur_f, 1.0))
    subprocess.run([
        'ffmpeg', '-y', '-v', 'error', '-i', str(mp4),
        '-vf', f'fps={fps_sheet:.3f},scale=480:-1,tile=4x3', '-frames:v', '1', str(sheet),
    ], check=True)
    print(f'Final MP4: {mp4} ({mp4.stat().st_size // 1024} KB, {dur}s)')
    print(f'Contact sheet: {sheet}')


if __name__ == '__main__':
    main()
