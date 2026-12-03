"""Isolated in-engine verification for MGR-style Blade Mode slicing.

Stages a private bin64 + homepath with freshly built jampgamex86_64.dll,
cgamex86_64.dll, and rd-vulkan_x86_64.dll (never modifies the installed game),
spawns NPCs in front of the player, aims Blade Mode at diagonal and horizontal
angles, executes live cuts, captures screenshots, and builds a contact sheet.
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
    usage = shutil.disk_usage(drive)
    free_gb = usage.free / (1024 ** 3)
    if free_gb < min_gb:
        raise SystemExit(f"Drive {drive} has only {free_gb:.1f} GB free (< {min_gb:.0f} GB floor)")


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--build-dir', default=str(HERE.parent / 'build' / 'x64' / 'Release'))
    ap.add_argument('--map', default='mp/duel1')
    ap.add_argument('--out', default=None)
    ap.add_argument('--size', default='1280x720')
    ap.add_argument('--fps', type=int, default=60)
    ap.add_argument('--timeout', type=int, default=180)
    a = ap.parse_args(argv)

    require_free_gb('C:\\')
    require_free_gb('D:\\')

    build = Path(a.build_dir).resolve()
    game_dll = build / 'jampgamex86_64.dll'
    cgame_dll = build / 'cgamex86_64.dll'
    rd_dll = build / 'rd-vulkan_x86_64.dll'
    for p in (game_dll, cgame_dll, rd_dll):
        if not p.exists():
            raise SystemExit(f"Missing build output: {p}")

    assets = xenjk_paths.gamedata()
    out = Path(a.out or (HERE.parent.parent / 'blademode-test' / ('run-' + time.strftime('%H%M%S')))).resolve()
    bin_dir = out / 'bin64'
    base_dir = out / 'home' / 'base'
    bin_dir.mkdir(parents=True, exist_ok=True)
    base_dir.mkdir(parents=True, exist_ok=True)

    # Stage isolated private bin64 + game/cgame DLLs
    shutil.copy2(assets / 'bin64' / 'xenjk.x86_64.exe', bin_dir / 'xenjk.x86_64.exe')
    shutil.copy2(assets / 'bin64' / 'SDL2.dll', bin_dir / 'SDL2.dll')
    shutil.copy2(rd_dll, bin_dir / 'rd-vulkan_x86_64.dll')
    shutil.copy2(game_dll, base_dir / 'jampgamex86_64.dll')
    shutil.copy2(cgame_dll, base_dir / 'cgamex86_64.dll')

    w, h = a.size.split('x')
    sets = {
        'r_mode': '-1', 'r_customwidth': w, 'r_customheight': h, 'r_fullscreen': '0', 'r_noborder': '1',
        's_volume': '0', 's_musicvolume': '0', 'cl_motd': '0', 'net_enabled': '0', 'cl_autoRecordDemo': '0',
        'com_maxfps': str(a.fps), 'com_maxfpsMinimized': str(a.fps), 'com_maxfpsUnfocused': str(a.fps),
        'r_screenshotJpegQuality': '92', 'g_gametype': '0', 'cg_fov': '90', 'con_notifytime': '0',
        'cg_draw2D': '1', 'cg_drawGun': '1', 'cg_thirdPerson': '1', 'g_spawnInvulnerability': '0',
        'bot_enable': '0', 'g_destroyer': '0', 'g_airship': '0',
        'g_bladeMode': '2', 'g_bladeModeScale': '0.15', 'g_bladeModeRange': '180', 'g_bladeModeDebug': '1',
        'cg_bladeModeDebug': '1', 'cg_gore': '2', 'cg_goreSaber': '1',
        'model': 'tifa',
    }
    (base_dir / 'autoexec.cfg').write_text(''.join(f'seta {k} "{v}"\n' for k, v in sets.items()), encoding='utf-8')

    def wt(frames):
        return f'wait {max(1, int(frames))}'

    # Script: spawn Stormtrooper in front of Tifa (notarget so he stands cleanly), enter Blade Mode,
    # aim 35-deg diagonal cut, slice, capture slide + tumble + seared rim; then repeat with 0-deg horizontal cut.
    L = [
        f'devmap {a.map}', wt(180),
        'togglemenu', wt(20),
        'team free', wt(60),
        'notarget', 'god', 'weapon 1', wt(30),
        'npc spawn stormtrooper', wt(40),
        'screenshot bm00_ready', wt(10),
        # Enter Blade Mode (diagonal 35 deg)
        '+blademode', 'blademode_angle 35', wt(20),
        'screenshot bm01_aim_diag35', wt(10),
        # Slice!
        'blademode_cut 35', wt(3),
        'screenshot bm02_slash_flash', wt(8),
        'screenshot bm03_slide_sear', wt(14),
        '-blademode', wt(22),
        'screenshot bm04_tumble_mid', wt(45),
        'screenshot bm05_landed', wt(20),
        # Second test: step slightly forward/turn so spawn spot is fresh, horizontal 0-deg waist cut
        '+back', wt(15), '-back', wt(15),
        'npc spawn stormtrooper', wt(40),
        '+blademode', 'blademode_angle 0', wt(20),
        'screenshot bm06_aim_horiz0', wt(6),
        'blademode_cut 0', wt(10),
        'screenshot bm07_horiz_slide', wt(14),
        '-blademode', wt(30),
        'screenshot bm08_horiz_tumble', wt(30),
        'echo BLADEMODE_TEST_DONE', wt(10),
        'quit',
    ]
    (base_dir / 'bmtest.cfg').write_text('\n'.join(L) + '\n', encoding='utf-8')

    exe = bin_dir / 'xenjk.x86_64.exe'
    args = [
        str(exe),
        '+set', 'fs_basepath', str(assets),
        '+set', 'fs_homepath', str(out / 'home'),
        '+set', 'fs_game', 'base',
        '+set', 'logfile', '2',
        '+set', 'sv_cheats', '1',
        '+set', 'cl_renderer', 'rd-vulkan',
        '+set', 'xenjk_renderer', 'rd-vulkan',
        '+set', 'net_ip', '127.0.0.1',
        '+set', 'in_mouse', '0',
        '+set', 'in_nograb', '1',
        '+exec', 'bmtest.cfg',
    ]
    fg = rb.foreground_window()
    proc = rb.client_popen(args, str(bin_dir))
    t0, status = time.time(), 'timeout'
    while time.time() - t0 < a.timeout:
        rb.hide_client_windows(proc.pid, fg)
        if proc.poll() is not None:
            status = f'exited {proc.returncode}'
            break
        time.sleep(0.1)
    rb.stop_client(proc)

    shots = sorted(p for p in (base_dir / 'screenshots').glob('*') if p.suffix in ('.jpg', '.png', '.tga'))
    print(f'{status} after {time.time() - t0:.1f}s, {len(shots)} screenshots in {base_dir / "screenshots"}')
    if shots:
        from PIL import Image
        tw, th = 480, int(480 * int(h) / int(w))
        thumbs = [Image.open(p).convert('RGB').resize((tw, th)) for p in shots]
        cols = 3
        sheet = Image.new('RGB', (tw * cols, th * ((len(thumbs) + cols - 1) // cols)))
        for i, im in enumerate(thumbs):
            sheet.paste(im, ((i % cols) * tw, (i // cols) * th))
        sheet.save(out / 'sheet.jpg', quality=90)
        print(f'sheet: {out / "sheet.jpg"}')

    log = base_dir / 'qconsole.log'
    if log.exists():
        print('=== LOG HIGHLIGHTS ===')
        for line in log.read_text(encoding='utf-8', errors='replace').splitlines():
            if any(k in line for k in ('BLADEMODE', 'BladeMode', 'ERROR', 'Error', 'timescale', 'rd-vulkan', 'Vulkan')):
                print('  ' + line[:220])


if __name__ == '__main__':
    main()
