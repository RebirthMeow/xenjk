"""Capture the playable Giant Saber-Spear Throw & Star Destroyer Hull Pin showcase on Beauclair (w3_city):
  - True Canon Scale: 80 m (46x) EVA Unit-01 vs 100 m (58x) Heisei Godzilla vs 1.07 km Imperial Star Destroyer
  - Shot A (eva_spear_pin_wide.mp4 + 3x3 contact sheet):
      Panoramic skyline shot framing Beauclair, 80 m EVA, 100 m roaring Gojira, and the full 1.07 km Star Destroyer
      in one unbroken wide frame as EVA hurls its giant neon-green lightsaber-spear, skewers Gojira, rockets him
      skyward across the bay, and slams/pins him dead-flush onto the Star Destroyer ventral hull!
  - Shot B (eva_spear_pin_followcam.mp4 + 3x3 contact sheet):
      Live playable EVA piloting (+altattack) with cg_evaSpearCam 1 dynamically tracking the spear throw ->
      sweeping alongside sky-rocketing 100 m Gojira -> pulling out beneath the Star Destroyer hull on impact!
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


def build_contact_sheet(mp4: Path, sheet_dst: Path, times: list[float], labels: list[str],
                        tmp_dir: Path, keep_stills: dict[int, Path] = None):
    tmp_dir.mkdir(parents=True, exist_ok=True)
    pw, ph = 640, 360
    cols, rows = 3, 3
    sheet = Image.new('RGB', (pw * cols, ph * rows), (14, 16, 20))
    dr = ImageDraw.Draw(sheet)
    for idx, (t_sec, lbl) in enumerate(zip(times[:9], labels[:9])):
        fp = tmp_dir / f'f{idx:02d}.jpg'
        extract_frame(mp4, t_sec, fp)
        if keep_stills and idx in keep_stills:
            shutil.copy2(fp, keep_stills[idx])
        im = Image.open(fp).convert('RGB').resize((pw, ph), Image.LANCZOS)
        px = (idx % cols) * pw
        py = (idx // cols) * ph
        sheet.paste(im, (px, py))
        dr.rectangle([px, py, px + pw, py + 24], fill=(10, 12, 16))
        dr.text((px + 10, py + 6), f'{idx + 1}. {lbl} ({t_sec:.2f}s)', fill=(242, 250, 255))
        dr.rectangle([px, py, px + pw - 1, py + ph - 1], outline=(75, 85, 100))
    sheet.save(sheet_dst, quality=92)
    print(f'  Sheet: {sheet_dst}')


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--build-dir', default=str(TOOLS.parent / 'build' / 'x64' / 'Release'))
    ap.add_argument('--eva-pk3', default=str(TOOLS.parent.parent / 'eva-pack' / 'zz_eva_unit01.pk3'))
    ap.add_argument('--kaiju-pk3', default=str(TOOLS.parent.parent / 'kaiju-pack' / 'zz_kaiju_heisei.pk3'))
    ap.add_argument('--out', default=str(TOOLS.parent.parent / 'kaiju-test' / 'spear-pin'))
    ap.add_argument('--size', default='1280x720')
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
        'g_gametype': '0', 'cg_fov': '96', 'con_notifytime': '0',
        'cg_draw2D': '0', 'cg_drawFPS': '0', 'cg_drawTimer': '0', 'cg_drawGun': '0', 'cg_thirdPerson': '1',
        'cg_scorePlums': '0', 'g_spawnInvulnerability': '0',
        'bot_enable': '0', 'g_destroyer': '32000 0 11200 90', 'g_airship': '0',
        'g_evaScale': '46.0', 'cg_evaCockpitCutin': '0', 'cg_evaSaberColor': '1', 'cg_evaSpearCam': '1',
        'g_kaijuScale': '58.0',
        'model': 'tifa',
    }
    (base_dir / 'autoexec.cfg').write_text(''.join(f'seta {k} "{v}"\n' for k, v in sets.items()), encoding='utf-8')

    def wt(n):
        return f'wait {max(1, int(n))}'

    if not a.rerender_only:
        # Pass 1a: Panoramic wide skyline shot on Beauclair (w3_city)
        # Frames Beauclair city + 80m EVA + 100m roaring Heisei Godzilla + full 1.07km Imperial Star Destroyer!
        rec_wide = [
            'set g_destroyer "32000 0 11200 90"',
            'devmap w3_city', wt(260),
            'togglemenu', wt(20),
            'team free', wt(60),
            'notarget', 'god', 'noclip', wt(20),
            'eva 46 at 3475 -2200 2950 39 nocage stand', wt(15),
            'kaiju 58 block at 12500 5200 2000 219', wt(15),
            'kaiju_roar', wt(10),
            'setviewpos -9500 -4200 7600 8', wt(20),
            'g_synchronousClients 1', wt(10),
            'record eva_spear_pin_wide', wt(75),
            'eva_throw', wt(540),
            'stoprecord', 'g_synchronousClients 0', wt(15),
            'quit',
        ]
        (base_dir / 'capture_wide.cfg').write_text('\n'.join(rec_wide) + '\n', encoding='utf-8')
        st1, dt1 = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'capture_wide.cfg', timeout=180)
        print(f'Pass 1a (w3_city wide skyline): {st1} in {dt1:.1f}s')
        if (base_dir / 'qconsole.log').exists():
            shutil.copy2(base_dir / 'qconsole.log', out / 'pass1a.log')

        # Pass 1b: Playable 80m EVA piloting (+altattack) with cg_evaSpearCam 1 on Beauclair (w3_city)!
        # EVA spawns on verified solid Beauclair plaza (3475, -919, 3007) facing 100m Gojira in Beauclair bay.
        # Wait wt(1350) after eva_board so the 6.5s Beat A+B+C boarding sequence finishes 100% into EVA_PHASE_PILOT.
        rec_follow = [
            'set g_destroyer "32000 0 11200 90"',
            'devmap w3_city', wt(260),
            'togglemenu', wt(20),
            'team free', wt(60),
            'notarget', 'god', wt(20),
            'setviewpos 3475 -919 3032 34', wt(20),
            'eva 46 at 3475 -919 3007 34 nocage', wt(15),
            'kaiju 58 block at 12500 5200 2000 214', wt(15),
            'eva_board', wt(1350),
            'kaiju_roar', wt(10),
            'g_synchronousClients 1', wt(10),
            'record eva_spear_pin_followcam', wt(75),
            '+altattack', wt(20), '-altattack', wt(680),
            'stoprecord', 'g_synchronousClients 0', wt(15),
            'quit',
        ]
        (base_dir / 'capture_follow.cfg').write_text('\n'.join(rec_follow) + '\n', encoding='utf-8')
        st2, dt2 = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, assets, home_dir, 'capture_follow.cfg', timeout=210)
        print(f'Pass 1b (w3_city playable followcam): {st2} in {dt2:.1f}s')
        if (base_dir / 'qconsole.log').exists():
            shutil.copy2(base_dir / 'qconsole.log', out / 'pass1b.log')

    def render_demo(stem: str, extra_cmds: list[str], timeout: int = 160) -> Path:
        demos = sorted((base_dir / 'demos').glob(f'{stem}*.dm_26'))
        if not demos:
            print(f'  WARNING: No demo found for {stem}')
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

    wide_mp4 = render_demo('eva_spear_pin_wide', [
        'seta cg_thirdPerson -1',
        'seta cg_drawGun 0',
        'seta cg_fov 96',
        'seta cg_evaSpearCam 0',
    ])
    if wide_mp4 and wide_mp4.exists():
        dur = ffprobe_duration(wide_mp4)
        print(f'  Wide duration: {dur:.2f}s')
        fracs = [0.05, 0.16, 0.21, 0.27, 0.34, 0.42, 0.50, 0.64, 0.86]
        times = [min(max(0.05, dur * f), max(0.05, dur - 0.08)) for f in fracs]
        labels = [
            'Standoff over Beauclair',
            'EVA Wind-up & Throw',
            'Giant Spear In Flight',
            'Gojira Impaled -> Launch',
            'Sky-Rocket Carry (Mid)',
            'Approaching Star Destroyer',
            'Hull Impact Shockwave!',
            'Shockwave Ring Expanding',
            'Pinned Under Star Destroyer',
        ]
        build_contact_sheet(
            wide_mp4, out / 'eva_spear_pin_wide_sheet.jpg', times, labels,
            out / 'frames_wide',
            keep_stills={4: out / 'still_wide_carry.jpg', 6: out / 'still_wide_impact.jpg', 8: out / 'still_wide_pinned.jpg'},
        )

    follow_mp4 = render_demo('eva_spear_pin_followcam', [
        'seta cg_thirdPerson 1',
        'seta cg_drawGun 0',
        'seta cg_fov 94',
        'seta cg_evaSpearCam 1',
    ])
    if follow_mp4 and follow_mp4.exists():
        dur = ffprobe_duration(follow_mp4)
        print(f'  Followcam duration: {dur:.2f}s')
        fracs = [0.04, 0.13, 0.19, 0.25, 0.31, 0.38, 0.45, 0.58, 0.78]
        times = [min(max(0.05, dur * f), max(0.05, dur - 0.08)) for f in fracs]
        labels = [
            'Playable EVA Pilot View',
            '+altattack Spear Hurl',
            'Follow-Cam: Spear Chase',
            'Follow-Cam: Gojira Skewered',
            'Follow-Cam: Skyward Carry',
            'Follow-Cam: Star Destroyer Looms',
            'Follow-Cam: Hull Slam Shockwave',
            'Follow-Cam: Pull-Back Pin Hero',
            'Follow-Cam: Wide Pin Hold',
        ]
        build_contact_sheet(
            follow_mp4, out / 'eva_spear_pin_followcam_sheet.jpg', times, labels,
            out / 'frames_follow',
            keep_stills={4: out / 'still_follow_carry.jpg', 6: out / 'still_follow_impact.jpg', 7: out / 'still_follow_pinned.jpg'},
        )


if __name__ == '__main__':
    main()
