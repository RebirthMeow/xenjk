#!/usr/bin/env python3
"""Draft 2 (Section 2): Grounded giant 80m EVA running stride physics ->
60m Metal (Kiryu) Absolute Zero attack across open Beauclair bay ->
True MGR slow-mo Blade Mode (~4.8s at 60fps) with visible tilting cut plane & 5 deliberate cleaves ->
Snap back to 1.0x speed as Kiryu's glowing molten-seared titanium chunks collapse defeated into the bay."""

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
EVA_POS = '13000 -750 160 0'
KIRYU_POS = '19100 -450 -110 180'


def ws(sec: float) -> str:
    # Under `fixedtime 16`, Cbuf ticks 2 waits per 16ms frame -> EXACTLY 125 waits = 1.000s game time (bit-exact!)
    return ot.wt(round(sec * 125))


def wt(frames: int) -> str:
    return ot.wt(frames)


def build_draft2_cfg() -> list[str]:
    rec = [
        'echo === DRAFT 2: GROUNDED EVA RUN -> KIRYU ATTACK -> TRUE MGR SLOW-MO BLADE MODE -> DEFEAT ===',
        'devmap w3_city', wt(360),
        'togglemenu', wt(15),
        'team free', wt(60),
        'god', 'weapon 2', 'g_synchronousClients 1', wt(10),
        # 1. Start EVA Unit-01 at the EXACT Draft 1 shoreline position (100% grounded!) facing ENE into wide open bay
        f'eva 46 at {EVA_POS} nocage ground', ws(0.15),
        # 2. Place 60m Metal (Kiryu) across the wide-open sunlit blue bay facing EVA (NO Gojira visible yet!)
        f'mecha 35 at {KIRYU_POS}', ws(0.15),
        # 3. Board EVA immediately (cockpit cut-in skipped in Draft 2 standalone so recording begins right as EVA stands ready)
        'setviewpos 12700 -750 220 0', wt(20),
        'fixedtime 16',
        'eva_board',
        # Wait through Beat A (2.2s) + Beat B (2.1s) + Beat C (2.2s) -> EVA enters EVA_PHASE_PILOT ready on shoreline!
        ws(6.80),

        # ==================== DRAFT 2 RECORDING ====================
        'record draft2',
        'echo D2_01_EVA_READY', 'viewpos',
        # Establishing beat: 80m EVA facing straight East across the wide-open sunlit bay toward 60m Metal (Kiryu)!
        # Slight downward look-angle keeps camera high at EVA's mid-back looking cleanly over EVA's shoulders!
        'lookat 19100 -450 -460 300', ws(0.65), 'viewpos',

        # Beat 1: Grounded giant 80m EVA charging straight into the wide-open blue bay (~1,900 u/s, foot-planted strides!)
        'echo D2_02_EVA_RUN_OPEN_BAY',
        '+forward', ws(0.85), 'viewpos', ws(0.85), 'viewpos',
        '-forward', ws(0.10), 'viewpos',

        # Beat 2: 60m Metal (Kiryu) roars, opens Absolute Zero chest doors & blasts full blazing icy-cyan beam across open bay!
        'echo D2_03_KIRYU_ATTACK',
        'kaiju_breath kiryu', ws(1.05), 'viewpos',
        # Crisp sidestep around the icy beam that aligns EVA dead-square with Kiryu (Y~-450) in close Blade Mode range!
        '+moveleft', '+forward', ws(0.24), '-moveleft', ws(0.18), '-forward', 'viewpos',
        'lookat 19100 -450 -480 220', ws(0.32), 'viewpos',

        # Beat 3: TRUE MGR SLOW-MO BLADE MODE (~1.45s game time * 4.0x demo slow-mo = ~5.8s silky 60fps slow-mo!)
        # Each bm_cut starts EVA's giant green slash immediately and lands the cleave 135ms later right as the blade passes through Kiryu!
        'echo D2_04_BLADEMODE_ENTER',
        '+blademode', 'bm_enter',
        'bm_angle 0 110', ws(0.22), 'viewpos',
        'echo D2_04_CUT1_HORIZ',
        'bm_cut 0 28', ws(0.18),
        # Smoothly tilt glowing cut plane to -38 deg -> diagonal upper torso cleave!
        'bm_angle -38 110', ws(0.14),
        'echo D2_04_CUT2_DIAG_L',
        'bm_cut -38 33', ws(0.18),
        # Smoothly sweep glowing cut plane across to +38 deg -> counter-diagonal X-cleave!
        'bm_angle 38 120', ws(0.14),
        'echo D2_04_CUT3_DIAG_R',
        'bm_cut 38 30', ws(0.18),
        # Smoothly rotate cut plane vertical (90 deg) -> samurai centerline cleave!
        'bm_angle 90 110', ws(0.14),
        'echo D2_04_CUT4_VERT',
        'bm_cut 90 28', ws(0.18),
        # Final swift cross-cut at -20 deg while chunks hang suspended with glowing molten seams!
        'bm_angle -20 100', ws(0.14),
        'echo D2_04_CUT5_FINISH',
        'bm_cut -20 25', ws(0.22),

        # Beat 4: Release Blade Mode -> snap cleanly back to 1.0x speed as Kiryu's molten titanium chunks collapse defeated!
        'echo D2_05_BLADEMODE_EXIT_DEFEAT',
        '-blademode', 'bm_exit', 'timescale 1',
        ws(2.80), 'viewpos',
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
        'g_evaScale': '46.0', 'g_kaijuScale': '58.0', 'g_kaijuAggroRange': '0',
        'g_bladeMode': '1', 'g_bladeModeScale': '0.15', 'g_bladeModeRange': '180', 'g_bladeModeDebug': '1',
        'cg_bladeModeDebug': '1', 'cg_bladeModeTint': '1', 'cg_bladeModeGuide': '1', 'cg_bladeModeCamSide': '7',
        'cg_evaCockpitCutin': '0', 'cg_evaSaberColor': '1', 'cg_evaSpearCam': '1',
        'cg_gore': '2', 'cg_goreSaber': '1',
    }
    (base_dir / 'autoexec.cfg').write_text(''.join(f'seta {k} "{v}"\n' for k, v in sets.items()), encoding='utf-8')

    stem = 'draft2'
    if not args.render_only:
        (base_dir / 'draft2_rec.cfg').write_text('\n'.join(build_draft2_cfg()) + '\n', encoding='utf-8')
        rec_extra = ot.BEAUCLAIR + ['r_customwidth', '640', 'r_customheight', '360']
        st, dt = ot.run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, ot.GAME, home_dir,
                               'draft2_rec.cfg', rec_extra, timeout=240)
        shutil.copy2(base_dir / 'qconsole.log', OUT_DIR / 'draft2_record.log')
        print(f'Draft 2 record: {st} in {dt:.1f}s')
        for line in (OUT_DIR / 'draft2_record.log').read_text(encoding='utf-8', errors='replace').splitlines():
            if any(k in line for k in ('D2_', 'BLADEMODE', 'CG_BladeMode', ') :', 'Spawned', 'Kiryu', 'ERROR')):
                print(' ', line)

    if not args.record_only:
        for old in (base_dir / 'videos').glob(f'{stem}*.*') if (base_dir / 'videos').exists() else []:
            old.unlink()
        # CRITICAL: freeze demo clock at 2% during 2-frame Vulkan shader warmup so ZERO seconds of demo are lost,
        # then restore timescale 1 and immediately start 60fps capture with cg_bladeModeDemoScale 4.2 slow-mo!
        rend = [
            'seta s_khz 44',
            'seta cl_videoCodec h264', 'seta cl_videoGPU 1', f'seta cl_aviFrameRate {ot.FPS}',
            'seta cg_thirdPerson 1', 'seta cg_thirdPersonRange 105', 'seta cg_fov 94',
            'seta cg_draw2D 0',
            'seta cg_bladeModeTint 1', 'seta cg_bladeModeGuide 1', 'seta cg_bladeModeCamSide 7', 'seta cg_bladeModeDemoScale 4.2',
            'seta cg_evaCockpitCutin 0', 'seta cg_evaSaberColor 1',
            'seta timescale 0.02',
            f'demo {stem}', 'wait 2', 'seta timescale 1', f'video {stem}',
        ]
        (base_dir / 'draft2_ren.cfg').write_text('\n'.join(rend) + '\n', encoding='utf-8')
        st2, dt2 = ot.run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, ot.GAME, home_dir,
                                 'draft2_ren.cfg', ot.BEAUCLAIR, timeout=240, until=f'to videos/{stem}.')
        print(f'Draft 2 render: {st2} in {dt2:.1f}s')
        vids = sorted((base_dir / 'videos').glob(f'{stem}*.*'), key=lambda p: p.stat().st_size)
        if vids:
            raw_mp4 = OUT_DIR / 'draft2_raw.mp4'
            final_mp4 = OUT_DIR / 'draft2_section2.mp4'
            preview_mp4 = OUT_DIR / 'draft2_preview.mp4'
            sheet_jpg = OUT_DIR / 'draft2_sheet.jpg'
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
                '-vf', 'fps=1.2,scale=480:-2,tile=4x4', '-frames:v', '1',
                str(sheet_jpg),
            ], check=True)
            print(f'Draft 2 MP4: {final_mp4} ({final_mp4.stat().st_size // 1024} KB)')
            print(f'Draft 2 preview: {preview_mp4}')
            print(f'Draft 2 sheet: {sheet_jpg}')


if __name__ == '__main__':
    main()
