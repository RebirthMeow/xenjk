#!/usr/bin/env python3
"""Draft 1 (Section 1): Star Destroyer bow flee -> 44.1 kHz studio wind/chute drop ->
street strafe right up to static blocking tail -> visible-anchor 2-swing aimed grapple ->
clean foot landing facing 80m EVA -> run up & +use board -> silent-roar LCL cockpit -> EVA activation."""

from __future__ import annotations

import argparse
import pathlib
import shutil
import subprocess
import sys
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))  # tools/
import xenjk_paths  # noqa: E402  (the game and local folders from any worktree)

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import one_take_trailer as ot  # noqa: E402

OUT_DIR = xenjk_paths.research('kaiju-test', 'one-take')
SHIP = '32110 1940 8200 180'
EVA_POS = '12650 -800 160 15'
TAIL_POS = '8930 3940 170 125'


def ws(sec: float) -> str:
    # Under `fixedtime 16`, Cbuf ticks 2 waits per 16ms frame -> EXACTLY 125 waits = 1.000s game time (bit-exact!)
    return ot.wt(round(sec * 125))


def wt(frames: int) -> str:
    return ot.wt(frames)


def build_draft1_cfg() -> list[str]:
    rec = [
        'echo === DRAFT 1: ESCAPE -> 44KHZ CHUTE -> STATIC TAIL -> AIMED 2-SWING GRAPPLE -> LAND -> EVA BOARD ===',
        'devmap w3_city', wt(360),
        'togglemenu', wt(15),
        'team free', wt(60),
        'god', 'weapon 2', 'g_synchronousClients 1', wt(10),
        # 1. Spawn 6 Stormtroopers flush on the Star Destroyer bow ridge flanking Tifa
        'setviewpos 13580 1865 8568 180', ws(0.10), 'npc spawn stormtrooper', ws(0.08),
        'setviewpos 13520 2015 8564 180', ws(0.10), 'npc spawn stormtrooper', ws(0.08),
        'setviewpos 12940 1855 8526 180', ws(0.10), 'npc spawn stormtrooper', ws(0.08),
        'setviewpos 12830 2025 8518 180', ws(0.10), 'npc spawn stormtrooper', ws(0.08),
        'setviewpos 12630 1865 8506 180', ws(0.10), 'npc spawn stormtrooper', ws(0.08),
        'setviewpos 12530 2015 8500 180', ws(0.10), 'npc spawn stormtrooper', ws(0.08),
        # 2. Park 80m EVA Unit-01 100% GROUNDED on the wide sunlit vineyard plateau facing E/ENE over the open harbor bay!
        f'eva 46 at {EVA_POS} nocage ground', ws(0.15),
        # 3. Place 100m Heisei Gojira (tailonly -> static non-wagging KAIJU_CLIP_TAIL_BLOCK!) perpendicular across the street!
        f'kaiju 44 tailonly at {TAIL_POS}', ws(0.15),
        # 4. Lock exact 16ms fixedtime determinism, then place Tifa sprinting west down Star Destroyer bow ridge
        'setviewpos 13180 1940 8545 180', wt(30),
        'fixedtime 16',
        'setviewpos 13180 1940 8545 180', ws(0.15),

        # ==================== DRAFT 1 RECORDING ====================
        'record draft1',
        'echo D1_01_BOW_FLEE',
        '+forward',
    ]
    # Exact 7.95s bow sprint + panoramic skydive -> opens chute slightly lower so she lands well east of the stone arch!
    for i in range(7):
        rec += [ws(1.0), f'echo D1_DROP_{i}', 'viewpos']
    rec += [ws(0.95), 'echo D1_02_CHUTE', 'npc kill all',
            '+moveup', ws(0.15), '-moveup', '-forward']
    for i in range(3):
        if i == 1:
            rec += ['+moveleft', ws(0.75), f'echo D1_CHUTE_{i}', 'viewpos']
        elif i == 2:
            rec += [ws(0.40), '-moveleft', ws(0.35), f'echo D1_CHUTE_{i}', 'viewpos']
        else:
            rec += [ws(0.75), f'echo D1_CHUTE_{i}', 'viewpos']

    # Smoothly turn east down the wide sunlit cobblestone harbor road RIGHT UP TO Gojira's static blocking tail wall!
    rec += ['echo D1_03_STREET_RUN', 'lookat 9150 2180 700 360', ws(0.45), 'viewpos']
    rec += ['+forward', '+moveleft', ws(0.35), '-moveleft', ws(1.55), 'echo D1_03B_AT_TAIL_WALL', 'viewpos']
    # Stop squarely on open sunlit cobblestones right in front of Gojira's colossal static black-scaled tail wall!
    rec += ['-forward', ws(0.32), 'echo D1_03C_AIM_TOWER', 'viewpos']

    # Visibly tilt camera UP directly onto the REAL SOLID SE roof corner of the sunlit blue harbor tower IN VIEW!
    rec += ['lookat 9094 2305 1105 340', ws(0.50), 'viewpos']
    # Swing #1: fire dark-steel grapple onto the REAL solid blue tower roof, steer slightly right (+moveright)
    # to swing CLEANLY OVER Gojira's static tail & roofs (X~9220), then release & dive off the eastern rooftop
    # edge (X~9905, Z~822) straight down over the open Z=210 harbor square to Z~530 BELOW the Wooden Harbor Crane!
    rec += ['echo D1_04_GRAPPLE1_AIM', '+forward', '+use',
            'grapple 9094 2305 1105', '+moveright', 'lookat 11000 1650 715 580', ws(0.32),
            '-moveright', ws(0.30), 'viewpos',
            '-use', 'grapple release', ws(0.76), 'viewpos', ws(0.58), 'viewpos']

    # Swing #2: Tifa is over open harbor square BELOW the Blue-and-Brick Harbor Tower / Crane (11000 1650 715)!
    # Crisp 0.74s low-arc pendulum whip around the tower (stays Z~550..600, ZERO pop-up!) -> lands ON FEET on dry stone quay!
    rec += ['echo D1_04B_GRAPPLE2_AIM',
            'lookat 11000 1650 715 100', ws(0.06), 'viewpos',
            '+use', 'grapple 11000 1650 715', '+moveright', ws(0.42), 'viewpos',
            '-moveright', 'lookat 12650 -800 550 340', ws(0.32), 'viewpos']

    # Cleanly release Grapple #2 LOW -> drop squarely ON FEET on the dry sunlit stone harbor quay facing 80m EVA!
    rec += ['echo D1_04C_RELEASE_LAND', '-use', 'grapple release', ws(1.05), 'viewpos', '-forward',
            'lookat 12650 -800 1800 380', ws(0.55), 'viewpos']

    # Take in towering grounded 80m EVA Unit-01 across the harbor cove -> crisp sprint right to the pier edge -> +use launch!
    rec += ['echo D1_05_APPROACH_EVA', 'lookat 12650 -800 420 240', '+forward', ws(0.62), '-forward', 'viewpos',
            '+use', ws(0.12), '-use', 'eva_board', 'echo D1_05B_BOARDING', 'viewpos']

    # Clean silent-roar Entry Plug insertion -> 3D amber LCL cockpit -> EVA activation & saber ignite!
    rec += [ws(2.4), 'echo D1_06_COCKPIT_SILENT', 'kaiju_clear', 'npc kill all',
            ws(4.6), 'echo D1_07_EVA_READY', 'viewpos',
            ws(1.0), 'stoprecord', 'fixedtime 0', wt(10), 'quit']
    return rec


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument('--record-only', action='store_true')
    ap.add_argument('--render-only', action='store_true')
    args = ap.parse_args()

    ot.require_free_gb('C:\\')
    ot.require_free_gb('D:\\')

    bin_dir, home_dir, base_dir = ot.stage_env(OUT_DIR)
    (base_dir / 'openjk.cfg').unlink(missing_ok=True)

    sets = {
        'r_mode': '-1', 'r_customwidth': str(ot.W), 'r_customheight': str(ot.H), 'r_fullscreen': '0', 'r_noborder': '1',
        'r_swapInterval': '0', 'sv_fps': '60',
        's_khz': '44', 's_volume': '0.8', 's_musicvolume': '0', 's_muteWhenMinimized': '0', 's_muteWhenUnfocused': '0',
        'cl_motd': '0', 'cl_autoRecordDemo': '0', 'com_maxfps': str(ot.FPS), 'com_maxfpsMinimized': str(ot.FPS),
        'com_maxfpsUnfocused': str(ot.FPS), 'g_gametype': '0', 'fraglimit': '0', 'timelimit': '0',
        'bot_enable': '0', 'con_notifytime': '0',
        'cg_drawFPS': '0', 'cg_drawTimer': '0', 'cg_scorePlums': '0', 'cg_draw2D': '0', 'cg_thirdPerson': '1',
        'cg_thirdPersonRange': '105', 'cg_fov': '92', 'cg_ambienceVolume': '0', 'cg_noTaunt': '1',
        'g_spawnInvulnerability': '0', 'model': ot.TIFA, 'r_cloth': '1',
        'g_destroyer': SHIP, 'g_airship': '0', 'g_chute': 'swing 2',
        'g_evaScale': '46.0', 'g_kaijuScale': '58.0', 'g_kaijuAggroRange': '0',
        'cg_evaCockpitCutin': '1', 'cg_evaSaberColor': '1', 'cg_evaSpearCam': '1',
        'cg_gore': '2', 'cg_goreSaber': '1',
        'cl_yawspeed': '140', 'cl_pitchspeed': '140',
    }
    (base_dir / 'autoexec.cfg').write_text(''.join(f'seta {k} "{v}"\n' for k, v in sets.items()), encoding='utf-8')

    stem = 'draft1'
    if not args.render_only:
        (base_dir / 'draft1_rec.cfg').write_text('\n'.join(build_draft1_cfg()) + '\n', encoding='utf-8')
        # Record at fast 640x360 (bit-exact identical .dm_26 under fixedtime 16, 4x faster!), then render at 1280x720!
        rec_extra = ot.BEAUCLAIR + ['r_customwidth', '640', 'r_customheight', '360']
        st, dt = ot.run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, ot.GAME, home_dir,
                               'draft1_rec.cfg', rec_extra, timeout=300)
        shutil.copy2(base_dir / 'qconsole.log', OUT_DIR / 'draft1_record.log')
        print(f'Draft 1 record: {st} in {dt:.1f}s')
        for line in (OUT_DIR / 'draft1_record.log').read_text(encoding='utf-8', errors='replace').splitlines():
            if any(k in line for k in ('D1_', 'Grapple', ') :', 'Spawned', 'EVA Unit-01', 'ERROR')):
                print(' ', line)

    if not args.record_only:
        for old in (base_dir / 'videos').glob(f'{stem}*.*') if (base_dir / 'videos').exists() else []:
            old.unlink()
        rend = [
            'seta s_khz 44',
            'seta cl_videoCodec h264', 'seta cl_videoGPU 1', f'seta cl_aviFrameRate {ot.FPS}',
            'seta cg_thirdPerson 1', 'seta cg_thirdPersonRange 105', 'seta cg_fov 92',
            'seta cg_evaCockpitCutin 1', 'seta cg_evaSaberColor 1',
            f'demo {stem}', 'wait 8', f'video {stem}',
        ]
        (base_dir / 'draft1_ren.cfg').write_text('\n'.join(rend) + '\n', encoding='utf-8')
        st2, dt2 = ot.run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, ot.GAME, home_dir,
                                 'draft1_ren.cfg', ot.BEAUCLAIR, timeout=240, until=f'to videos/{stem}.')
        print(f'Draft 1 render: {st2} in {dt2:.1f}s')
        vids = sorted((base_dir / 'videos').glob(f'{stem}*.*'), key=lambda p: p.stat().st_size)
        if vids:
            raw_mp4 = OUT_DIR / 'draft1_raw.mp4'
            final_mp4 = OUT_DIR / 'draft1_section1.mp4'
            preview_mp4 = OUT_DIR / 'draft1_preview.mp4'
            sheet_jpg = OUT_DIR / 'draft1_sheet.jpg'
            shutil.copy2(vids[-1], raw_mp4)
            subprocess.run([
                'ffmpeg', '-y', '-v', 'error', '-i', str(raw_mp4),
                '-c:v', 'libx264', '-preset', 'medium', '-crf', '18', '-pix_fmt', 'yuv420p',
                '-movflags', '+faststart',
                '-c:a', 'aac', '-b:a', '192k', '-ar', '44100',
                str(final_mp4),
            ], check=True)
            subprocess.run([
                'ffmpeg', '-y', '-v', 'error', '-i', str(final_mp4),
                '-vf', 'scale=512:-2,fps=15',
                '-c:v', 'libx264', '-preset', 'fast', '-crf', '24',
                '-c:a', 'aac', '-b:a', '128k', '-ar', '44100',
                str(preview_mp4),
            ], check=True)
            subprocess.run([
                'ffmpeg', '-y', '-v', 'error', '-i', str(final_mp4),
                '-vf', 'fps=0.65,scale=480:-2,tile=4x5', '-frames:v', '1',
                str(sheet_jpg),
            ], check=True)
            print(f'Draft 1 MP4: {final_mp4} ({final_mp4.stat().st_size // 1024} KB)')
            print(f'Draft 1 preview: {preview_mp4}')
            print(f'Draft 1 sheet: {sheet_jpg}')


if __name__ == '__main__':
    main()
