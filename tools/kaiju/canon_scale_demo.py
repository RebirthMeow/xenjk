"""Capture a True Canon Scale visual study in xenjk (37 JKA units = 1 meter):
  - Tifa:             1.7 m  =    64 u (1.0x)
  - Mutant Rancor:   ~6.5 m  =  ~240 u (native JKA)
  - EVA Unit-01:     80.0 m  = 2,944 u (46.0x)
  - Heisei Gojira:  100.0 m  = 3,712 u (58.0x)
  - Star Destroyer: 1,070 m  = 39,600 u (in-game Rogue Leader model; 67% of 1.6 km canon)

Produces:
  1) 60fps H.264 MP4 of Tifa boarding true 80m (46x) EVA Unit-01 (canon_boarding.mp4)
  2) 5 full-res 1280x720 stills + labeled 2x2 poster (canon_scale_sheet.jpg):
     - Shot 1: Tifa (1.7m) at the feet of true 80m (46x) EVA Unit-01
     - Shot 2: Upright 80m (46x) EVA Unit-01 vs native Mutant Rancor (~6.5m)
     - Shot 3: Upright 80m (46x) EVA Unit-01 vs 100m (58x) roaring Heisei Gojira (+ Rancor at their feet)
     - Shot 4a: Panoramic full 1.07 km Imperial Star Destroyer over Beauclair (w3_city) with 100m Gojira pinned beneath
     - Shot 4b: Hero close-up of 100m Gojira skewered flush onto the Star Destroyer ventral hull
"""
import argparse
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path
from PIL import Image, ImageDraw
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
               timeout: int, wait_wrote: str = None, extra_args: list[str] = None):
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
    ] + (extra_args or []) + [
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


def extract_frame(mp4: Path, t_sec: float, dst: Path):
    subprocess.run(
        ['ffmpeg', '-y', '-ss', f'{t_sec:.3f}', '-i', str(mp4),
         '-frames:v', '1', '-q:v', '2', str(dst)],
        check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--build-dir', default=str(TOOLS.parent / 'build' / 'x64' / 'Release'))
    ap.add_argument('--eva-pk3', default=str(TOOLS.parent.parent / 'eva-pack' / 'zz_eva_unit01.pk3'))
    ap.add_argument('--kaiju-pk3', default=str(TOOLS.parent.parent / 'kaiju-pack' / 'zz_kaiju_heisei.pk3'))
    ap.add_argument('--out', default=str(TOOLS.parent.parent / 'kaiju-test' / 'canon-scale'))
    ap.add_argument('--size', default='1280x720')
    ap.add_argument('--skip-boarding', action='store_true')
    ap.add_argument('--rerender-only', action='store_true')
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

    if not a.rerender_only:
        for sub in ('demos', 'videos', 'screenshots'):
            d = base_dir / sub
            if d.exists():
                shutil.rmtree(d, ignore_errors=True)
    else:
        for sub in ('videos', 'screenshots'):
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
        'cg_draw2D': '0', 'cg_drawFPS': '0', 'cg_drawTimer': '0', 'cg_drawGun': '0', 'cg_thirdPerson': '0',
        'cg_scorePlums': '0', 'g_spawnInvulnerability': '0',
        'bot_enable': '0', 'g_destroyer': '-16000 0 6800 0', 'g_airship': '0',
        'g_evaScale': '46.0', 'cg_evaCockpitCutin': '1', 'cg_evaSaberColor': '1',
        'g_kaijuScale': '58.0',
        'model': 'tifa',
    }
    (base_dir / 'autoexec.cfg').write_text(''.join(f'seta {k} "{v}"\n' for k, v in sets.items()), encoding='utf-8')

    def wt(n):
        return f'wait {max(1, int(n))}'

    # Pass 1a: Shots 1, 2, 3, and 4b on xenjk_showcase!
    # Pass 2 uses `cg_fpls 1; cg_thirdPerson 0; cg_drawGun 0` for Shots 2, 3, 4a, 4b -> forces
    # 100% pure first-person invisible camera even while holding WP_SABER!
    rec = [
        'devmap xenjk_showcase', wt(220),
        'togglemenu', wt(20),
        'team free', wt(60),
        'notarget', 'god', wt(20),
    ]

    if not a.skip_boarding:
        rec += [
            'cg_thirdPerson 1',
            'setviewpos -300 0 40 0', wt(15),
            'eva 46 at 0 0 40 0', wt(30),
            'g_synchronousClients 1', wt(10),
            'record canon_boarding', wt(20),
            '+use', wt(12), '-use', wt(540),
            'stoprecord', 'g_synchronousClients 0', wt(15),
            '+use', wt(12), '-use', wt(110),
            'eva_clear', wt(25),
        ]

    # Shot 1: Tifa (1.7m) at the feet of 80m (46x) EVA Unit-01 (3rd-person Tifa visible!)
    rec += [
        'eva 46 at 260 0 40 180', wt(15),
        'setviewpos -380 0 40 0', wt(15),
        'g_synchronousClients 1', wt(10),
        'record canon_tifa_foot', wt(160),
        'stoprecord', 'g_synchronousClients 0', wt(10),
        'eva_clear', wt(15),
    ]

    # Shot 2: Upright 80m (46x) EVA Unit-01 vs Native Mutant Rancor (~6.5m) on the deck!
    rec += [
        'noclip', wt(10),
        'setviewpos 0 -300 40 90', wt(15),
        'npc spawn mutant_rancor', wt(20),
        'eva 46 at 0 340 40 -15 nocage stand', wt(15),
        'setviewpos 3050 40 1520 180', wt(15),
        'g_synchronousClients 1', wt(10),
        'record canon_shot2_rancor', wt(160),
        'stoprecord', 'g_synchronousClients 0', wt(10),
    ]

    # Shot 3: Upright 80m (46x) EVA vs 100m (58x) roaring Heisei Gojira (+ Rancor!)
    rec += [
        'eva_clear', wt(10),
        'eva 46 at -300 -1250 40 18 nocage stand',
        'kaiju 58 block at -300 1300 40 -24', wt(15),
        'kaiju_roar', wt(10),
        'setviewpos 3400 0 1850 180', wt(15),
        'g_synchronousClients 1', wt(10),
        'record canon_shot3_gojira', wt(170),
        'stoprecord', 'g_synchronousClients 0', wt(10),
    ]

    # Shot 4b: Hero Close-up — 100m Gojira pinned flush onto the Star Destroyer ventral belly!
    # Camera stays strictly inside xenjk_showcase skybox (2400, -2400, 2600) so ZERO grey sky edge!
    rec += [
        'eva_clear', 'kaiju_clear', wt(10),
        'kaiju 58 impaled at -4000 -400 2650 -35', wt(15),
        'setviewpos 2400 -2400 2600 163', wt(15),
        'g_synchronousClients 1', wt(10),
        'record canon_shot4b_pin', wt(160),
        'stoprecord', 'g_synchronousClients 0', wt(10),
        'quit',
    ]
    if not a.rerender_only:
        (base_dir / 'capture.cfg').write_text('\n'.join(rec) + '\n', encoding='utf-8')
        st1, dt1 = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'capture.cfg', timeout=180)
        print(f'Pass 1a (shots 1,2,3,4b): {st1} in {dt1:.1f}s')
        if (base_dir / 'qconsole.log').exists():
            shutil.copy2(base_dir / 'qconsole.log', out / 'pass1a.log')

        # Pass 1b: Shot 4a — Full 1.07 km Imperial Star Destroyer bow-to-stern over Beauclair (w3_city)
        # with 100m Heisei Gojira pinned flush beneath the forward hull!
        rec_sd = [
            'set g_destroyer "32000 0 9500 90"',
            'devmap w3_city', wt(260),
            'togglemenu', wt(20),
            'team free', wt(60),
            'notarget', 'god', 'noclip', wt(20),
            'kaiju 58 impaled at 29500 8000 5250 180', wt(20),
            'setviewpos -9000 -3500 7400 0', wt(20),
            'g_synchronousClients 1', wt(10),
            'record canon_stardestroyer_wide', wt(180),
            'stoprecord', 'g_synchronousClients 0', wt(15),
            'quit',
        ]
        (base_dir / 'capture_sd.cfg').write_text('\n'.join(rec_sd) + '\n', encoding='utf-8')
        st1b, dt1b = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'capture_sd.cfg', timeout=150)
        print(f'Pass 1b (shot 4a w3_city full Star Destroyer): {st1b} in {dt1b:.1f}s')
        if (base_dir / 'qconsole.log').exists():
            shutil.copy2(base_dir / 'qconsole.log', out / 'pass1b.log')

    def render_demo(stem: str, extra_cmds: list[str], timeout: int = 75) -> Path:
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
        for attempt in range(2):
            st, dt = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'render.cfg',
                                timeout=timeout, wait_wrote=stem)
            print(f'Pass 2 ({stem} H.264, try {attempt + 1}): {st} in {dt:.1f}s')
            vids = [v for v in sorted((base_dir / 'videos').glob(f'{stem}*.*')) if v.stat().st_size > 1024]
            if vids:
                dst = out / f'{stem}.mp4'
                shutil.copy2(vids[-1], dst)
                print(f'  Video: {dst} ({dst.stat().st_size // 1024} KB)')
                return dst
        return None

    if not a.skip_boarding and not a.rerender_only:
        render_demo('canon_boarding', ['seta cg_thirdPerson 1', 'seta cg_fov 90'], timeout=200)

    # cg_thirdPerson -1 + cg_drawGun 0 = 100% pure cinematic invisible first-person camera even with WP_SABER!
    fp_cmds = [
        'seta cg_thirdPerson -1',
        'seta cg_thirdPersonPitchOffset 0',
        'seta cg_thirdPersonVertOffset 0',
        'seta cg_drawGun 0',
    ]
    jobs = [
        ('canon_tifa_foot', 'shot1_tifa_vs_eva', [
            'seta cg_thirdPerson 1', 'seta cg_thirdPersonRange 240',
            'seta cg_thirdPersonAngle 20', 'seta cg_thirdPersonPitchOffset -22',
            'seta cg_thirdPersonVertOffset 28', 'seta cg_fov 90',
        ]),
        ('canon_shot2_rancor', 'shot2_eva_vs_rancor', fp_cmds + ['seta cg_fov 96']),
        ('canon_shot3_gojira', 'shot3_eva_vs_gojira', fp_cmds + ['seta cg_fov 102']),
        ('canon_stardestroyer_wide', 'shot4_gojira_vs_stardestroyer', fp_cmds + ['seta cg_fov 94']),
        ('canon_shot4b_pin', 'shot4b_gojira_pinned_closeup', fp_cmds + ['seta cg_fov 96']),
    ]

    extracted = {}
    for demo_stem, shot_stem, cmds in jobs:
        mp4 = render_demo(demo_stem, cmds, timeout=120)
        if mp4 and mp4.exists():
            dur = ffprobe_duration(mp4)
            dst = out / f'{shot_stem}.jpg'
            extract_frame(mp4, max(0.05, dur * 0.45), dst)
            extracted[shot_stem] = dst
            print(f'  Extracted {shot_stem} @ {max(0.05, dur * 0.45):.2f}s (dur {dur:.2f}s) -> {dst}')

    # Build crisp labeled 2x2 comparison poster (Shots 1, 2, 3, 4a)
    poster_panels = [
        ('shot1_tifa_vs_eva', '1. Tifa (1.7m / 64u) at feet of 80m (46x / 2,944u) EVA Unit-01'),
        ('shot2_eva_vs_rancor', '2. 80m (46x) EVA Unit-01 vs Native Mutant Rancor (~6.5m / 240u)'),
        ('shot3_eva_vs_gojira', '3. 80m (46x) EVA Unit-01 vs 100m (58x / 3,712u) Heisei Gojira'),
        ('shot4_gojira_vs_stardestroyer', '4. 100m (58x) Heisei Gojira pinned to Star Destroyer (1.07 km / 39,600u)'),
    ]
    pw, ph = 640, 360
    poster = Image.new('RGB', (pw * 2, ph * 2), (16, 18, 22))
    dr = ImageDraw.Draw(poster)
    for idx, (stem, title) in enumerate(poster_panels):
        px = (idx % 2) * pw
        py = (idx // 2) * ph
        if stem in extracted:
            im = Image.open(extracted[stem]).convert('RGB').resize((pw, ph), Image.LANCZOS)
            poster.paste(im, (px, py))
        dr.rectangle([px, py, px + pw, py + 24], fill=(12, 14, 18))
        dr.text((px + 10, py + 6), title, fill=(245, 250, 255))
        dr.rectangle([px, py, px + pw - 1, py + ph - 1], outline=(80, 90, 105))
    poster_path = out / 'canon_scale_sheet.jpg'
    poster.save(poster_path, quality=92)
    print(f'Poster written: {poster_path}')


if __name__ == '__main__':
    main()
