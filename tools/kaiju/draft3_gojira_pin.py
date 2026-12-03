#!/usr/bin/env python3
"""Draft 3 (Section 3): 100m Heisei Gojira emerges from Beauclair bay ->
Blasts blue Atomic Breath hitting EVA with real crimson damage flash, camera jolt & stagger recoil ->
Grounded back-and-forth giant melee brawl with pure dark-crimson arterial blood ->
100% straight-line Giant Saber-Spear throw (EVA hand -> Gojira chest -> Star Destroyer ventral hull, ZERO bend!) ->
Wide IMAX Star Destroyer hull pin with blood pouring & dripping everywhere."""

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
# Starts right in the wide-open Beauclair bay where Draft 2 ends (after Kiryu's defeat!)
EVA_POS = '15650 -350 -110 18'
GOJIRA_SUB_POS = '17900 380 -3600 202'


def ws(sec: float) -> str:
    # Under `fixedtime 16`, Cbuf ticks 2 waits per 16ms frame -> EXACTLY 125 waits = 1.000s game time (bit-exact!)
    return ot.wt(round(sec * 125))


def wt(frames: int) -> str:
    return ot.wt(frames)


def build_draft3_cfg() -> list[str]:
    rec = [
        'echo === DRAFT 3: GOJIRA BAY EMERGENCE -> ATOMIC BREATH HIT -> BLOODY BRAWL -> STRAIGHT-LINE STAR DESTROYER PIN ===',
        'devmap w3_city', wt(360),
        'togglemenu', wt(15),
        'team free', wt(60),
        'god', 'weapon 2', 'g_synchronousClients 1', wt(10),
        # 1. Start EVA Unit-01 in the wide-open bay right where Draft 2 finished
        f'eva 46 at {EVA_POS} nocage', ws(0.15),
        # 2. Keep 100m Heisei Gojira submerged beneath the shallow bay water, ready to rise with a roar!
        f'kaiju 58 idle at {GOJIRA_SUB_POS}', ws(0.15),
        # 3. Board EVA immediately (skipping boarding beats in Draft 3 standalone so recording starts right in EVA_PHASE_PILOT)
        'setviewpos 15300 -450 20 15', wt(20),
        'fixedtime 16',
        'eva_board',
        ws(6.80),

        # ==================== DRAFT 3 RECORDING ====================
        'record draft3',
        'echo D3_01_BAY_READY', 'viewpos',
        # Establishing beat over open bay -> 100m Heisei Gojira RISES SHIN-DEEP OUT OF THE BLUE BAY WATER WITH A ROAR!
        'lookat 17900 380 -180 280', ws(0.40),
        'echo D3_02_GOJIRA_EMERGE',
        'kaiju_wake gojira', ws(1.90), 'viewpos',

        # Beat 2: Gojira blasts blue Atomic Breath straight into EVA's chest -> SUSTAINED CRIMSON FLASH + JOLT + BRACED STAGGER!
        'echo D3_03_ATOMIC_BREATH_HIT',
        'kaiju_breath gojira', ws(1.55), 'viewpos',
        # EVA powers through the beam impact, surges back forward into close bay melee range!
        'lookat 17900 380 -160 220',
        '+forward', ws(0.55), '-forward', 'viewpos',

        # Beat 3: Back-and-forth giant lightsaber brawl in the open bay with pure dark-crimson arterial blood!
        'echo D3_04_MELEE_BLOOD_1',
        '+attack', ws(0.18), '-attack', ws(0.90), 'viewpos',
        # Gojira counters with a colossal tail whip while EVA steps cleanly back over the open bay centerline (zero building clip!)
        'echo D3_04B_GOJIRA_COUNTER',
        'kaiju_whip gojira', '+back', ws(0.28), '-back', ws(0.72), 'viewpos',
        # EVA surges straight back forward into close bay melee range & lands heavy combo slashes #2 and #3 -> massive crimson blood sprays!
        'echo D3_04C_MELEE_BLOOD_2',
        'lookat 17900 380 -120 180', '+forward', ws(0.38), '-forward',
        '+attack', ws(0.18), '-attack', ws(0.82),
        '+attack', ws(0.18), '-attack', ws(0.90), 'viewpos',

        # Beat 4: EPIC CLIMAX — 100% STRAIGHT-LINE GIANT SABER-SPEAR THROW -> IMPALES GOJIRA -> PINS TO STAR DESTROYER!
        # EVA stands cleanly in open bay along the Star Destroyer's centerline (~2,100u in front of taller Gojira)
        # so the upward throw ray (~+30-35°) shoots straight from EVA's hand -> through Gojira's chest -> dead-center Star Destroyer belly!
        'echo D3_05_STRAIGHT_SPEAR_THROW',
        'lookat 17900 380 260 180', ws(0.24), 'viewpos',
        '+altattack', ws(0.20), '-altattack',
        # Watch full unbroken straight-line fly -> impale -> sky-rocket carry -> wide IMAX Star Destroyer hull pin + dripping blood!
        ws(1.20), 'echo D3_06_SPEAR_CARRY', 'viewpos',
        ws(1.80), 'echo D3_07_STAR_DESTROYER_PIN', 'viewpos',
        ws(3.80), 'echo D3_08_BLOOD_DRIP_FINALE', 'viewpos',
        'stoprecord', 'fixedtime 0', wt(10), 'quit',
    ]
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
        'cg_thirdPersonRange': '105', 'cg_fov': '94', 'cg_ambienceVolume': '0', 'cg_noTaunt': '1',
        'g_spawnInvulnerability': '0', 'model': ot.TIFA, 'r_cloth': '1',
        'g_destroyer': SHIP, 'g_airship': '0',
        'g_evaScale': '46.0', 'g_kaijuScale': '58.0', 'g_kaijuAggroRange': '0', 'g_kaijuHealth': '20000',
        'cg_evaCockpitCutin': '0', 'cg_evaSaberColor': '1', 'cg_evaSpearCam': '1',
        'cg_gore': '2', 'cg_goreSaber': '1',
    }
    (base_dir / 'autoexec.cfg').write_text(''.join(f'seta {k} "{v}"\n' for k, v in sets.items()), encoding='utf-8')

    stem = 'draft3'
    if not args.render_only:
        (base_dir / 'draft3_rec.cfg').write_text('\n'.join(build_draft3_cfg()) + '\n', encoding='utf-8')
        rec_extra = ot.BEAUCLAIR + ['r_customwidth', '640', 'r_customheight', '360']
        st, dt = ot.run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, ot.GAME, home_dir,
                               'draft3_rec.cfg', rec_extra, timeout=240)
        shutil.copy2(base_dir / 'qconsole.log', OUT_DIR / 'draft3_record.log')
        print(f'Draft 3 record: {st} in {dt:.1f}s')
        for line in (OUT_DIR / 'draft3_record.log').read_text(encoding='utf-8', errors='replace').splitlines():
            if any(k in line for k in ('D3_', 'Spear', 'hurled', 'Spawned', ') :', 'ERROR')):
                print(' ', line)

    if not args.record_only:
        for old in (base_dir / 'videos').glob(f'{stem}*.*') if (base_dir / 'videos').exists() else []:
            old.unlink()
        rend = [
            'seta s_khz 44',
            'seta cl_videoCodec h264', 'seta cl_videoGPU 1', f'seta cl_aviFrameRate {ot.FPS}',
            'seta cg_thirdPerson 1', 'seta cg_thirdPersonRange 105', 'seta cg_fov 94',
            'seta cg_draw2D 0',
            'seta cg_evaCockpitCutin 0', 'seta cg_evaSaberColor 1', 'seta cg_evaSpearCam 1',
            'seta cg_gore 2', 'seta cg_goreSaber 1',
            'seta timescale 0.02',
            f'demo {stem}', 'wait 2', 'seta timescale 1', f'video {stem}',
        ]
        (base_dir / 'draft3_ren.cfg').write_text('\n'.join(rend) + '\n', encoding='utf-8')
        st2, dt2 = ot.run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, ot.GAME, home_dir,
                                 'draft3_ren.cfg', ot.BEAUCLAIR, timeout=240, until=f'to videos/{stem}.')
        print(f'Draft 3 render: {st2} in {dt2:.1f}s')
        vids = sorted((base_dir / 'videos').glob(f'{stem}*.*'), key=lambda p: p.stat().st_size)
        if vids:
            raw_mp4 = OUT_DIR / 'draft3_raw.mp4'
            final_mp4 = OUT_DIR / 'draft3_section3.mp4'
            preview_mp4 = OUT_DIR / 'draft3_preview.mp4'
            sheet_jpg = OUT_DIR / 'draft3_sheet.jpg'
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
                '-vf', 'fps=1.0,scale=480:-2,tile=4x4', '-frames:v', '1',
                str(sheet_jpg),
            ], check=True)
            print(f'Draft 3 MP4: {final_mp4} ({final_mp4.stat().st_size // 1024} KB)')
            print(f'Draft 3 preview: {preview_mp4}')
            print(f'Draft 3 sheet: {sheet_jpg}')


if __name__ == '__main__':
    main()
