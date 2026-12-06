"""Capture two real in-engine verifications for 60 m (35x) Millennium Mechagodzilla (Kiryu):
  1) kiryu_scale_lineup.jpg:
     Triple True Canon Scale lineup (cg_thirdPerson -1 free-cam):
     60m (35x) Kiryu (roaring with Absolute Zero chest doors open!) vs
     80m (46x) EVA Unit-01 (standing with giant neon-green saber!) vs
     100m (58x) Heisei Gojira (roaring with atomic-blue dorsal fins!).
  2) eva_vs_kiryu_blademode.mp4 + eva_vs_kiryu_sheet.jpg:
     Playable 80m (46x) EVA Unit-01 facing 60m (35x) Kiryu Mechagodzilla,
     entering MGR Blade Mode slow-mo and carving Kiryu into glowing molten-metal chunks
     with 4 directional giant lightsaber slashes (0, -35, +35, 90 deg)!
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
               timeout: int, wait_wrote: str = None):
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
            if 'Wrote ' in txt and wait_wrote in txt:
                time.sleep(0.5)
                status = 'rendered'
                break
        time.sleep(0.1)
    rb.stop_client(proc)
    return status, time.time() - t0


def ffprobe_duration(mp4: Path) -> float:
    out = subprocess.check_output(
        ['ffprobe', '-v', 'error', '-show_entries', 'format=duration',
         '-of', 'default=noprint_wrappers=1:nokey=1', str(mp4)],
        text=True,
    ).strip()
    return float(out)


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--build-dir', default=str(TOOLS.parent / 'build' / 'x64' / 'Release'))
    ap.add_argument('--eva-pk3', default=str(TOOLS.parent.parent / 'eva-pack' / 'zz_eva_unit01.pk3'))
    ap.add_argument('--gojira-pk3', default=str(TOOLS.parent.parent / 'kaiju-pack' / 'zz_kaiju_heisei.pk3'))
    ap.add_argument('--kiryu-pk3', default=str(TOOLS.parent.parent / 'kaiju-pack' / 'zz_kaiju_kiryu.pk3'))
    ap.add_argument('--out', default=str(TOOLS.parent.parent / 'kaiju-test' / 'kiryu-blademode'))
    ap.add_argument('--size', default='1280x720')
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
    shutil.copy2(Path(a.gojira_pk3).resolve(), base_dir / 'zz_kaiju_heisei.pk3')
    shutil.copy2(Path(a.kiryu_pk3).resolve(), base_dir / 'zz_kaiju_kiryu.pk3')

    for sub in ('demos', 'videos', 'screenshots'):
        d = base_dir / sub
        if d.exists():
            shutil.rmtree(d, ignore_errors=True)
    cfg_cache = base_dir / 'openjk.cfg'
    if cfg_cache.exists():
        cfg_cache.unlink()

    w, h = a.size.split('x')
    sets = {
        'r_mode': '-1', 'r_customwidth': w, 'r_customheight': h, 'r_fullscreen': '0', 'r_noborder': '1',
        'r_novis': '1',
        's_volume': '0.8', 's_musicvolume': '0', 's_muteWhenMinimized': '0',
        'cl_motd': '0', 'net_enabled': '0', 'cl_autoRecordDemo': '0',
        'com_maxfps': '60', 'com_maxfpsMinimized': '60', 'com_maxfpsUnfocused': '60',
        'g_gametype': '0', 'cg_fov': '100', 'con_notifytime': '0',
        'cg_draw2D': '0', 'cg_drawFPS': '0', 'cg_drawTimer': '0', 'cg_drawGun': '0', 'cg_thirdPerson': '1',
        'cg_scorePlums': '0', 'g_spawnInvulnerability': '0',
        'bot_enable': '0', 'g_destroyer': '-16000 0 6800 0', 'g_airship': '0',
        'g_evaScale': '46.0', 'cg_evaCockpitCutin': '0', 'cg_evaSaberColor': '1',
        'g_kaijuScale': '58.0', 'g_kaijuHealth': '5000',
        'model': 'tifa',
    }
    (base_dir / 'autoexec.cfg').write_text(''.join(f'seta {k} "{v}"\n' for k, v in sets.items()), encoding='utf-8')

    def wt(n):
        return f'wait {max(1, int(n))}'

    # Pass 1a: Triple True Canon Scale Lineup (60m Kiryu + 80m EVA + 100m Heisei Gojira!)
    rec_lineup = [
        'devmap xenjk_showcase', wt(220),
        'togglemenu', wt(20),
        'team free', wt(60),
        'notarget', 'god', 'noclip', wt(20),
        # Left: 60m (35x) Kiryu roaring with Absolute Zero chest doors open!
        'mecha 35 at -1500 -2400 40 22',
        # Center: 80m (46x) EVA Unit-01 standing upright with giant neon-green lightsaber!
        'eva 46 at -1500 -100 40 0 nocage stand',
        # Right: 100m (58x) Heisei Gojira roaring with atomic-blue dorsal fins!
        'kaiju 58 at -1500 2450 40 -22', wt(20),
        'kaiju_roar', wt(15),
        'setviewpos 2600 0 1850 180', wt(20),
        'g_synchronousClients 1', wt(10),
        'record kiryu_lineup', wt(160),
        'stoprecord', 'g_synchronousClients 0', wt(15),
        'quit',
    ]
    (base_dir / 'cap_lineup.cfg').write_text('\n'.join(rec_lineup) + '\n', encoding='utf-8')
    st1a, dt1a = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'cap_lineup.cfg', 110)
    print(f'Pass 1a (triple lineup): {st1a} in {dt1a:.1f}s')

    # Pass 1b: Playable 80m (46x) EVA Unit-01 Blade Mode multi-slicing 60m (35x) Kiryu Mechagodzilla!
    rec_bm = [
        'devmap xenjk_showcase', wt(220),
        'togglemenu', wt(20),
        'team free', wt(60),
        'notarget', 'god', wt(20),
        # Spawn EVA (nocage) at showcase deck center (0, 0, 40) facing East (yaw=0)
        'setviewpos -240 0 40 0', wt(15),
        'eva 46 at 0 0 40 0 nocage', wt(20),
        # Board EVA Unit-01 and wait ~7.5s until Beat A (2.2s) + Beat B (2.2s) + Beat C (1.8s) finish -> PILOT!
        '+use', wt(12), '-use', wt(820),
        # Now piloting 80m (46x) EVA Unit-01! Spawn 60m (35x) Kiryu right in front at X=2150 facing West (180)!
        'mecha 35 at 2150 0 40 180', wt(25),
        'g_synchronousClients 1', wt(15),
        'record eva_vs_kiryu_bm', wt(25),
        # Kiryu roars & opens its Absolute Zero chest doors right in EVA's face!
        'kaiju_roar', wt(110),
        # EVA enters MGR Blade Mode slow-motion and delivers 4 directional giant lightsaber cleaves!
        '+blademode', wt(80),
        'bm_cut 0', wt(110),
        'bm_cut -35', wt(110),
        'bm_cut 35', wt(110),
        'bm_cut 90', wt(110),
        # Release Blade Mode -> real-time slow-mo release as the molten titanium chunks drift & crash!
        '-blademode', wt(220),
        'stoprecord', 'g_synchronousClients 0', wt(15),
        'quit',
    ]
    (base_dir / 'cap_bm.cfg').write_text('\n'.join(rec_bm) + '\n', encoding='utf-8')
    st1b, dt1b = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'cap_bm.cfg', 150)
    print(f'Pass 1b (EVA vs Kiryu Blade Mode): {st1b} in {dt1b:.1f}s')
    if (base_dir / 'qconsole.log').exists():
        shutil.copy2(base_dir / 'qconsole.log', out / 'pass1b.log')

    def render_demo(stem: str, extra_cmds: list[str], timeout: int = 160) -> Path:
        demos = sorted((base_dir / 'demos').glob(f'{stem}*.dm_26'))
        if not demos:
            return None
        demo_name = demos[-1].name
        ren = [
            'seta cl_videoCodec h264',
            'seta cl_videoGPU 1',
            'seta cl_aviFrameRate 60',
        ] + extra_cmds + [
            f'demo {demo_name}',
            'wait 6',
            f'video {stem}',
        ]
        (base_dir / 'render.cfg').write_text('\n'.join(ren) + '\n', encoding='utf-8')
        st, dt = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'render.cfg',
                            timeout=timeout, wait_wrote=stem)
        print(f'Pass 2 ({stem} H.264): {st} in {dt:.1f}s')
        vids = [v for v in sorted((base_dir / 'videos').glob(f'{stem}*.*')) if v.stat().st_size > 1024]
        if not vids:
            return None
        dst = out / f'{stem}.mp4'
        shutil.copy2(vids[-1], dst)
        print(f'  Video: {dst} ({dst.stat().st_size // 1024} KB)')
        return dst

    lineup_mp4 = render_demo('kiryu_lineup', [
        'seta cg_thirdPerson -1', 'seta cg_thirdPersonPitchOffset 0',
        'seta cg_thirdPersonVertOffset 0', 'seta cg_drawGun 0', 'seta cg_fov 106',
    ], timeout=100)
    if lineup_mp4:
        ldur = ffprobe_duration(lineup_mp4)
        dst = out / 'kiryu_scale_lineup.jpg'
        subprocess.run(
            ['ffmpeg', '-y', '-ss', f'{ldur * 0.45:.3f}', '-i', str(lineup_mp4),
             '-frames:v', '1', '-q:v', '2', str(dst)],
            check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        print(f'Lineup still: {dst}')

    bm_mp4 = render_demo('eva_vs_kiryu_bm', [
        'seta cg_thirdPerson 1', 'seta cg_fov 95',
    ], timeout=220)
    if bm_mp4:
        bdur = ffprobe_duration(bm_mp4)
        sheet = out / 'eva_vs_kiryu_sheet.jpg'
        step = max(0.25, bdur / 9.0)
        subprocess.run(
            ['ffmpeg', '-y', '-i', str(bm_mp4),
             '-vf', f'fps=1/{step:.4f},scale=640:360,tile=3x3',
             '-frames:v', '1', '-q:v', '3', str(sheet)],
            check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        print(f'Blade Mode sheet ({bdur:.2f}s): {sheet}')


if __name__ == '__main__':
    main()
