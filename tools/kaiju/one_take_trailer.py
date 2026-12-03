"""One Continuous Playable Gameplay Cross-Verse Trailer on Beauclair (w3_city).

Single unbroken .dm_26 gameplay take (zero teleports, zero mid-trailer title cards, zero black dips):
  1. Fleeing Stormtroopers shooting red bolts down the Imperial Star Destroyer bow -> leap -> skydive -> parachute
  2. Land right inside Beauclair city streets -> fast street strafing & weaving
  3. Blocked by a colossal Kaiju tail across the street (Gojira body hidden around corner — tease only!)
  4. Shoot web-swing grapple (EF_SWING) swinging from Beauclair buildings over the tail to parked 80m EVA Unit-01
  5. Board EVA (+use: Entry Plug grapple -> 3D LCL cockpit -> EVA rises & ignites giant neon-green lightsaber)
  6. Stride EVA into wide open waterfront clearing -> NO Gojira yet -> 60m Mechagodzilla (Kiryu) attacks!
  7. EVA enters Blade Mode (+blademode) -> multi-slices Kiryu into glowing molten-seared chunks!
  8. 100m Heisei Godzilla attacks -> back-and-forth fight with heavy EVA saber hits & massive arterial blood sprays!
  9. Climax: EVA hurls Giant Saber-Spear (+altattack) -> impales Gojira -> rockets him skyward -> slams & pins him
     onto the Imperial Star Destroyer ventral hull with dual shockwave rings & crimson blood pouring/dripping everywhere!
  (Holding off on Tifa celebration per owner direction.)
"""
import argparse
import os
import re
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

GAME = xenjk_paths.gamedata()
BUILD = TOOLS.parent / 'build' / 'x64' / 'Release'
EVA_PK3 = TOOLS.parent.parent / 'eva-pack' / 'zz_eva_unit01.pk3'
GOJIRA_PK3 = TOOLS.parent.parent / 'kaiju-pack' / 'zz_kaiju_heisei.pk3'
KIRYU_PK3 = TOOLS.parent.parent / 'kaiju-pack' / 'zz_kaiju_kiryu.pk3'

TIFA = 'ff7r_tifa__full4/default'
SHIP = '32110 1940 8200 180'  # bow over Beauclair harbor road facing west; ventral hull hovers high (Z~7600..8200) over the wide eastern bay!
W, H, FPS = 1280, 720, 60
WAITS_PER_SEC = 133  # calibrated under g_synchronousClients 1 at com_maxfps 60

BEAUCLAIR = [
    'r_sceneTerrainPush', '1', 'r_sceneLodBias', '2', 'r_sceneSpecAA', '0.18', 'r_sceneHideBand', '8',
    'r_sceneTreeWindShadows', '2', 'r_sceneShadowNearReach', '800', 'r_ssaoWorld', '0', 'r_charLinear', '3',
    'r_charHairNorm', '1', 'r_charHairOcc', '1', 'r_charHairOccAmbient', '1', 'r_sceneWaterChars', '1',
]


def wt(n):
    return f'wait {max(1, int(n))}'


def ws(sec):
    return wt(round(sec * WAITS_PER_SEC))


def require_free_gb(drive: str, min_gb: float = 20.0):
    free_gb = shutil.disk_usage(drive).free / (1024 ** 3)
    if free_gb < min_gb:
        raise SystemExit(f"Drive {drive} has only {free_gb:.1f} GB free (< {min_gb:.0f} GB floor)")


def run_client(exe: Path, bin_dir: Path, assets: Path, home_dir: Path, cfg_name: str,
               extra: list[str], timeout: int, until: str = None):
    args = [
        str(exe),
        '+set', 'fs_basepath', str(assets),
        '+set', 'fs_homepath', str(home_dir),
        '+set', 'fs_game', 'base',
        '+set', 'logfile', '2',
        '+set', 'net_enabled', '0',
        '+set', 'net_ip', '127.0.0.1',
        '+set', 'sv_pure', '0',
        '+set', 'sv_cheats', '1',
        '+set', 'cl_renderer', 'rd-vulkan',
        '+set', 'xenjk_renderer', 'rd-vulkan',
        '+set', 'in_mouse', '0',
        '+set', 'in_nograb', '1',
    ]
    for i in range(0, len(extra), 2):
        args += ['+set', extra[i], extra[i + 1]]
    args += ['+exec', cfg_name]

    log = home_dir / 'base' / 'qconsole.log'
    log.unlink(missing_ok=True)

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
    while time.time() - t0 < timeout:
        rb.hide_client_windows(proc.pid, fg)
        if proc.poll() is not None:
            status = f'exited {proc.returncode}'
            break
        if until and log.exists() and until in log.read_text(encoding='utf-8', errors='replace'):
            time.sleep(0.8)
            status = 'done'
            break
        time.sleep(0.2)
    rb.stop_client(proc)
    return status, time.time() - t0


def stage_env(out: Path):
    bin_dir = out / 'bin64'
    home_dir = out / 'home'
    base_dir = home_dir / 'base'
    bin_dir.mkdir(parents=True, exist_ok=True)
    base_dir.mkdir(parents=True, exist_ok=True)

    shutil.copy2(GAME / 'bin64' / 'xenjk.x86_64.exe', bin_dir / 'xenjk.x86_64.exe')
    shutil.copy2(GAME / 'bin64' / 'SDL2.dll', bin_dir / 'SDL2.dll')
    shutil.copy2(BUILD / 'rd-vulkan_x86_64.dll', bin_dir / 'rd-vulkan_x86_64.dll')
    shutil.copy2(BUILD / 'jampgamex86_64.dll', base_dir / 'jampgamex86_64.dll')
    shutil.copy2(BUILD / 'cgamex86_64.dll', base_dir / 'cgamex86_64.dll')
    for pk3 in (EVA_PK3, GOJIRA_PK3, KIRYU_PK3):
        if pk3.exists():
            shutil.copy2(pk3, base_dir / pk3.name)
    return bin_dir, home_dir, base_dir


def build_probe_cfg():
    """Probe the exact continuous drop -> Beauclair street landing -> street strafe -> web-swing arc."""
    rec = [
        'devmap w3_city', wt(900),
        'togglemenu', wt(20),
        'team free', wt(120),
        'god', 'weapon 2', 'g_synchronousClients 1', wt(10),
        # Spawn 4 stormtroopers behind Tifa on the Star Destroyer bow ridge (facing west = yaw 180)
        'setviewpos 5300 90 9240 180', ws(0.2), 'npc spawn stormtrooper', ws(0.15),
        'setviewpos 5200 160 9235 180', ws(0.2), 'npc spawn stormtrooper', ws(0.15),
        'setviewpos 5050 110 9225 180', ws(0.2), 'npc spawn stormtrooper', ws(0.15),
        # Place Tifa ahead of the stormtroopers on the bow ridge, fleeing west!
        'setviewpos 4550 125 9185 180', ws(0.25),
        'record probe_drop',
        'echo T_BOW_START',
        '+forward',
    ]
    # ~5.5s sprint off bow tip (4550 -> 2700 at ~340 u/s) + 3.0s skydive
    for i in range(9):
        rec += [ws(1.0), f'echo T_D{i}', 'viewpos']
    # Open parachute over Beauclair city and descend smoothly into the streets!
    rec += ['echo T_CHUTE_OPEN', '+moveup', ws(0.15), '-moveup']
    for i in range(14):
        rec += [ws(1.0), f'echo T_C{i}', 'viewpos']
    rec += ['-forward', 'echo T_LAND_END', 'viewpos', 'stoprecord', wt(20), 'quit']
    return rec


def build_probe_street_cfg():
    """Probe exact Beauclair street landing -> street strafe -> tail block -> building web-swing -> EVA arrival!"""
    rec = [
        'devmap w3_city', wt(900),
        'togglemenu', wt(20),
        'team free', wt(120),
        'god', 'weapon 2', 'g_synchronousClients 1', wt(10),
        # Spawn 5 stormtroopers on Star Destroyer bow behind Tifa
        'setviewpos 4850 65 9215 180', ws(0.15), 'npc spawn stormtrooper', ws(0.1),
        'setviewpos 4750 185 9210 180', ws(0.15), 'npc spawn stormtrooper', ws(0.1),
        'setviewpos 4650 105 9205 180', ws(0.15), 'npc spawn stormtrooper', ws(0.1),
        'setviewpos 4550 155 9200 180', ws(0.15), 'npc spawn stormtrooper', ws(0.1),
        # Pre-place EVA on Beauclair east terrace (3475, -919, 3007) facing east-northeast (yaw 25)
        'eva 46 at 3475 -919 3007 25 nocage', ws(0.2),
        # Place Gojira tucked low behind buildings on south side so his HUGE curled tail stretches across the street ahead!
        'kaiju 58 block at 2100 -2400 1400 35', ws(0.2),
        # Place Tifa fleeing west down the Star Destroyer bow!
        'setviewpos 4250 125 9170 180', ws(0.2),
        'record probe_street',
        'echo T_BOW_START',
        '+forward',
    ]
    # ~4.5s bow sprint + 3.0s skydive (7.5s total -> around X=1050, Z=4900)
    for i in range(7):
        rec += [ws(1.0), f'echo T_D{i}', 'viewpos']
    rec += [ws(0.4), 'echo T_CHUTE_OPEN', '+moveup', ws(0.15), '-moveup', '-forward']
    # Gentle canopy glide down into Beauclair city square (~4.5s)
    for i in range(5):
        rec += [ws(0.9), f'echo T_C{i}', 'viewpos']
    # Turn smoothly toward east-southeast (yaw ~ -15 / 345) & strafe through Beauclair streets!
    rec += ['echo T_TURN_EAST', '+left', ws(1.15), '-left', 'viewpos']
    rec += ['echo T_STRAFE_START', '+forward', '+moveleft', ws(0.6), '-moveleft', '+moveright', ws(0.6), '-moveright']
    rec += ['viewpos', ws(1.0), 'viewpos', ws(1.0), 'viewpos']
    # Jump & fire web-swing grapple from buildings over the street / tail toward EVA!
    rec += ['echo T_SWING_1', '+moveup', ws(0.15), '-moveup', '+use']
    for i in range(6):
        rec += [ws(0.5), f'echo T_SW1_{i}', 'viewpos']
    rec += ['+moveup', ws(0.15), '-moveup']  # launch flip off swing 1!
    for i in range(5):
        rec += [ws(0.5), f'echo T_SW2_{i}', 'viewpos']
    rec += ['-use', '-forward', ws(1.5), 'echo T_SWING_END', 'viewpos', 'stoprecord', wt(20), 'quit']
    return rec


def build_one_take_cfg():
    """Single unbroken continuous playable gameplay trailer on Beauclair (w3_city) stitching all 3 approved drafts:
    Section 1: Star Destroyer bow flee past Stormtroopers -> 44.1 kHz Bespin wind & cloth parachute ->
               Beauclair cobblestone street run right up to Gojira's static non-wagging blocking tail ->
               visible-anchor 2-swing dark-steel grapple (Blue Harbor Tower -> Blue-and-Brick Harbor Tower) ->
               dry stone quay landing facing 100% grounded 80m EVA Unit-01 -> pier sprint & +use boarding ->
               silent-roar 3D amber LCL cockpit -> EVA rises & ignites giant 3D-hilt neon-green lightsaber.
    Section 2: Grounded giant 80m EVA stride run (~1,900 u/s) straight into the wide-open blue bay ->
               60m Metal (Kiryu) blasts icy-cyan Absolute Zero beam -> EVA sidesteps into aligned mid-back framing ->
               true MGR slow-mo Blade Mode (4.2x demo slow-mo) with midnight-teal darkening, EVA tactical HUD,
               tilting 3D cut plane & 5 impact-synced chest/torso cuts -> snap back to daylight & 1.0x speed as
               Kiryu's diced titanium chunks collapse defeated into the bay.
    Section 3: 100m Heisei Gojira rises shin-deep out of Beauclair bay -> blasts blue Atomic Breath into EVA's chest
               (crimson damage flash + peripheral vignette + camera jolt + upright braced stagger recoil) ->
               grounded bloody 3D-hilt lightsaber melee brawl -> 100% laser-straight Giant Saber-Spear throw
               (EVA hand -> Gojira chest -> Star Destroyer ventral hull, zero bend) -> wide IMAX hull pin with
               dual shockwave rings & dark-crimson arterial blood pouring/dripping everywhere.
    (Holding off on Tifa celebration per owner direction.)
    """
    def wsf(sec: float) -> str:
        # Under `fixedtime 16`, Cbuf ticks 2 waits per 16ms frame -> EXACTLY 125 waits = 1.000s game time (bit-exact!)
        return wt(round(sec * 125))

    eva_pos = '12650 -800 160 0'
    tail_pos = '8930 3940 170 125'
    kiryu_pos = '17550 -520 -110 180'
    gojira_sub_pos = '17850 250 -3600 202'

    rec = [
        'echo === ONE-TAKE CONTINUOUS PLAYABLE TRAILER (SECTIONS 1 + 2 + 3 UNBROKEN) ===',
        'devmap w3_city', wt(360),
        'togglemenu', wt(15),
        'team free', wt(60),
        'god', 'weapon 2', 'g_synchronousClients 1', wt(10),
        # 1. Spawn 6 Stormtroopers flush on the Star Destroyer bow ridge flanking Tifa
        'setviewpos 13580 1865 8568 180', wsf(0.10), 'npc spawn stormtrooper', wsf(0.08),
        'setviewpos 13520 2015 8564 180', wsf(0.10), 'npc spawn stormtrooper', wsf(0.08),
        'setviewpos 12940 1855 8526 180', wsf(0.10), 'npc spawn stormtrooper', wsf(0.08),
        'setviewpos 12830 2025 8518 180', wsf(0.10), 'npc spawn stormtrooper', wsf(0.08),
        'setviewpos 12630 1865 8506 180', wsf(0.10), 'npc spawn stormtrooper', wsf(0.08),
        'setviewpos 12530 2015 8500 180', wsf(0.10), 'npc spawn stormtrooper', wsf(0.08),
        # 2. Park 80m EVA Unit-01 100% GROUNDED on the flat Beauclair east shoreline facing East into the wide open bay!
        f'eva 46 at {eva_pos} nocage ground', wsf(0.15),
        # 3. Static non-wagging Gojira tail blocking the cobblestone harbor road (body hidden!)
        f'kaiju 44 tailonly at {tail_pos}', wsf(0.15),
        # 4. Lock bit-exact 16ms fixedtime determinism & settle Tifa flush on Star Destroyer bow ridge (zero stale chute!)
        'setviewpos 13180 1940 8535 180', wt(40),
        'fixedtime 16',
        'setviewpos 13180 1940 8535 180', wsf(0.45),

        # ==================== ONE CONTINUOUS PLAYABLE RECORDING ====================
        'record one_take',

        # ---------- SECTION 1: BOW FLEE (RED BOLTS) -> FAST SKYDIVE & CHUTE -> STATIC TAIL -> 2-SWING GRAPPLE -> EVA BOARD ----------
        'echo T_01_BOW_FLEE',
        '+forward',
    ]
    # Faster aerodynamic dive (bellyTerminal 2100 + trackSpeed 885) trims ~1.1s off freefall while hitting the EXACT cobblestone spot!
    # Clear bow Stormtroopers right after Tifa clears the bow edge (T_DROP_2 = 3.0s) so ZERO stray red bolts rain onto Beauclair streets!
    for i in range(6):
        if i == 2:
            rec += [wsf(1.0), 'npc kill all', f'echo T_DROP_{i}', 'viewpos']
        else:
            rec += [wsf(1.0), f'echo T_DROP_{i}', 'viewpos']
    rec += [wsf(0.84), 'echo T_02_CHUTE',
            '+moveup', wsf(0.15), '-moveup', '-forward']
    for i in range(3):
        if i == 1:
            rec += ['+moveleft', wsf(0.75), f'echo T_CHUTE_{i}', 'viewpos']
        elif i == 2:
            rec += [wsf(0.40), '-moveleft', wsf(0.35), f'echo T_CHUTE_{i}', 'viewpos']
        else:
            rec += [wsf(0.75), f'echo T_CHUTE_{i}', 'viewpos']

    # Run down sunlit cobblestone harbor road right up to Gojira's static blocking tail wall
    rec += ['echo T_03_STREET_RUN', 'lookat 9150 2180 700 360', wsf(0.45), 'viewpos']
    rec += ['+forward', '+moveleft', wsf(0.35), '-moveleft', wsf(1.55), 'echo T_03B_AT_TAIL_WALL', 'viewpos']
    rec += ['-forward', wsf(0.32), 'echo T_03C_AIM_TOWER', 'viewpos']

    # Tilt camera UP onto the solid SE corner of the Blue Harbor Tower (9094 2305 1105) -> Grapple Swing #1
    rec += ['lookat 9094 2305 1105 340', wsf(0.50), 'viewpos']
    rec += ['echo T_04_GRAPPLE1_AIM', '+forward', '+use',
            'grapple 9094 2305 1105', '+moveright', 'lookat 11000 1650 715 580', wsf(0.32),
            '-moveright', wsf(0.30), 'viewpos',
            '-use', 'grapple release', wsf(0.76), 'viewpos', wsf(0.58), 'viewpos']

    # Low-arc pendulum Grapple Swing #2 onto Blue-and-Brick Harbor Tower (11000 1650 715) -> land ON FEET mid-quay facing EVA!
    rec += ['echo T_04B_GRAPPLE2_AIM',
            'lookat 11000 1650 715 100', wsf(0.06), 'viewpos',
            '+use', 'grapple 11000 1650 715', '+moveright', wsf(0.40), 'viewpos',
            '-moveright', 'lookat 12650 -800 550 280', wsf(0.20), 'viewpos']

    # Release Grapple #2 LOW -> land cleanly ON FEET on the dry stone harbor quay (never overshooting into cove water!)
    rec += ['echo T_04C_RELEASE_LAND', '-use', 'grapple release', '-forward', wsf(1.00), 'viewpos',
            'lookat 12650 -800 1800 360', wsf(0.45), 'viewpos']

    # Crisp 2-stride approach on dry stone right to the harbor railing -> +use grapple launch into EVA Entry Plug!
    rec += ['echo T_05_APPROACH_EVA', 'lookat 12650 -800 420 220', '+forward', wsf(0.30), '-forward', 'viewpos',
            '+use', wsf(0.12), '-use', 'eva_board', 'echo T_05B_BOARDING', 'viewpos']

    # Seamless exterior boarding (cockpit cut-in skipped!): Entry Plug locks into EVA's spine (Beat A, 2.2s),
    # then right as Beat C cuts to the front hero view of EVA waking up (bay 100% behind camera -> zero pop-in!),
    # swap street-blocking tail for 60m Kiryu across the open bay as EVA rises & ignites the 3D lightsaber!
    rec += [wsf(2.45), 'echo T_06_PLUG_LOCK_STAGE',
            'kaiju_clear', 'npc kill all',
            f'mecha 35 at {kiryu_pos}',
            wsf(2.15), 'echo T_07_EVA_READY', 'viewpos']

    # ---------- SECTION 2: GROUNDED EVA BAY CHARGE -> KIRYU BEAM -> TRUE MGR SLOW-MO BLADE MODE -> DEFEAT ----------
    # Establishing beat facing straight East across the wide-open sunlit bay toward 60m Metal (Kiryu)
    rec += ['lookat 17550 -520 -460 300', wsf(0.55), 'viewpos']
    # Grounded giant 80m EVA charging straight up right in front of Kiryu (~1,650u sword-blade range, dead-center!)
    rec += ['echo T_08_EVA_RUN_OPEN_BAY',
            '+forward', wsf(0.95), 'viewpos', wsf(0.90), 'viewpos',
            '-forward', wsf(0.10), 'viewpos']

    # 60m Metal (Kiryu) opens chest doors & blasts icy-cyan Absolute Zero beam -> EVA steps tight right in front of Kiryu!
    rec += ['echo T_09_KIRYU_ATTACK',
            'kaiju_breath kiryu', wsf(0.65), 'viewpos',
            '+moveleft', '+forward', wsf(0.12), '-moveleft', wsf(0.22), '-forward', 'viewpos',
            'lookat 17550 -520 -460 200', wsf(0.32), 'viewpos']

    # True MGR Slow-Mo Blade Mode (~1.45s game time * 4.2x demo slow-mo = ~6.1s silky 60fps slow-mo!)
    rec += ['echo T_10_BLADEMODE_ENTER',
            '+blademode', 'bm_enter',
            'bm_angle 0 110', wsf(0.22), 'viewpos',
            'echo T_10_CUT1_HORIZ', 'bm_cut 0 28', wsf(0.18),
            'bm_angle -38 110', wsf(0.14),
            'echo T_10_CUT2_DIAG_L', 'bm_cut -38 33', wsf(0.18),
            'bm_angle 38 120', wsf(0.14),
            'echo T_10_CUT3_DIAG_R', 'bm_cut 38 30', wsf(0.18),
            'bm_angle 90 110', wsf(0.14),
            'echo T_10_CUT4_VERT', 'bm_cut 90 28', wsf(0.18),
            'bm_angle -20 100', wsf(0.14),
            'echo T_10_CUT5_FINISH', 'bm_cut -20 25', wsf(0.22),
            'echo T_11_BLADEMODE_EXIT_DEFEAT',
            '-blademode', 'bm_exit', 'timescale 1',
            wsf(2.55), 'viewpos']

    # ---------- SECTION 3: GOJIRA BAY EMERGENCE -> ATOMIC BREATH HIT -> BLOODY BRAWL -> STRAIGHT-LINE PIN ----------
    # Spawn 100m Heisei Gojira completely unseen deep underwater (Z=-3600) & immediately rise shin-deep out of the bay with a roar!
    rec += ['echo T_12_GOJIRA_EMERGE',
            f'kaiju 58 idle at {gojira_sub_pos}',
            'lookat 17850 250 -180 320', wsf(0.25),
            'kaiju_wake gojira', wsf(1.95), 'viewpos']

    # Gojira blasts blue Atomic Breath into EVA's chest -> crimson damage flash + peripheral vignette + jolt + braced stagger!
    rec += ['echo T_13_ATOMIC_BREATH_HIT',
            'kaiju_breath gojira', wsf(1.55), 'viewpos',
            'lookat 17850 250 -160 220',
            '+forward', wsf(0.78), '-forward', 'viewpos']

    # Grounded back-and-forth giant 3D-hilt lightsaber brawl with pure dark-crimson arterial blood!
    rec += ['echo T_14_MELEE_BLOOD_1',
            '+attack', wsf(0.18), '-attack', wsf(0.90), 'viewpos',
            'echo T_14B_GOJIRA_COUNTER',
            'kaiju_whip gojira', '+back', wsf(0.26), '-back', wsf(0.72), 'viewpos',
            'echo T_14C_MELEE_BLOOD_2',
            'lookat 17850 250 -120 180', '+forward', wsf(0.52), '-forward',
            '+attack', wsf(0.18), '-attack', wsf(0.82),
            '+attack', wsf(0.18), '-attack', wsf(0.90), 'viewpos']

    # EPIC CLIMAX: 100% Straight-Line 3D-Hilt Giant Saber-Spear Throw -> Impales Gojira -> Star Destroyer Ventral Hull Pin!
    rec += ['echo T_15_STRAIGHT_SPEAR_THROW',
            'lookat 17850 250 260 180', wsf(0.24), 'viewpos',
            '+altattack', wsf(0.20), '-altattack',
            wsf(1.20), 'echo T_16_SPEAR_CARRY', 'viewpos',
            wsf(1.80), 'echo T_17_STAR_DESTROYER_PIN', 'viewpos',
            wsf(3.80), 'echo T_18_BLOOD_DRIP_FINALE', 'viewpos']

    # Hold off on celebration — clean end on bloody Star Destroyer pin climax!
    rec += ['stoprecord', 'fixedtime 0', 'g_synchronousClients 0', wt(15), 'quit']
    return rec


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=str(TOOLS.parent.parent / 'kaiju-test' / 'one-take'))
    ap.add_argument('--probe', action='store_true')
    ap.add_argument('--probe-street', action='store_true')
    ap.add_argument('--record', action='store_true')
    ap.add_argument('--render-only', action='store_true')
    ap.add_argument('--with-cockpit', action='store_true')
    a = ap.parse_args(argv)

    require_free_gb('C:\\')
    require_free_gb('D:\\')

    out = Path(a.out).resolve()
    bin_dir, home_dir, base_dir = stage_env(out)
    (base_dir / 'openjk.cfg').unlink(missing_ok=True)
    cockpit_val = '1' if a.with_cockpit else '0'

    sets = {
        'r_mode': '-1', 'r_customwidth': str(W), 'r_customheight': str(H), 'r_fullscreen': '0', 'r_noborder': '1',
        'r_swapInterval': '0', 'sv_fps': '60',
        's_khz': '44', 's_volume': '0.8', 's_musicvolume': '0', 's_muteWhenMinimized': '0', 's_muteWhenUnfocused': '0',
        'cl_motd': '0', 'cl_autoRecordDemo': '0', 'com_maxfps': str(FPS), 'com_maxfpsMinimized': str(FPS),
        'com_maxfpsUnfocused': str(FPS), 'g_gametype': '0', 'fraglimit': '0', 'timelimit': '0',
        'bot_enable': '0', 'con_notifytime': '0',
        'cg_drawFPS': '0', 'cg_drawTimer': '0', 'cg_scorePlums': '0', 'cg_draw2D': '0', 'cg_thirdPerson': '1',
        'cg_thirdPersonRange': '105', 'cg_fov': '93', 'cg_ambienceVolume': '0', 'cg_noTaunt': '1',
        'g_spawnInvulnerability': '0', 'model': TIFA, 'r_cloth': '1',
        'g_destroyer': SHIP, 'g_airship': '0', 'g_chute': 'swing 2 bellyTerminal 2100 trackSpeed 885',
        'g_evaScale': '46.0', 'g_evaCockpitCutin': cockpit_val, 'g_kaijuScale': '58.0', 'g_kaijuAggroRange': '0', 'g_kaijuHealth': '20000',
        'g_bladeMode': '1', 'g_bladeModeScale': '0.15', 'g_bladeModeRange': '180',
        'cg_bladeModeTint': '1', 'cg_bladeModeGuide': '1', 'cg_bladeModeCamSide': '4',
        'cg_evaCockpitCutin': cockpit_val, 'cg_evaSaberColor': '1', 'cg_evaSpearCam': '1',
        'cg_gore': '2', 'cg_goreSaber': '1', 'cg_ghoul2Marks': '0',
        'cl_yawspeed': '140', 'cl_pitchspeed': '140',
    }
    (base_dir / 'autoexec.cfg').write_text(''.join(f'seta {k} "{v}"\n' for k, v in sets.items()), encoding='utf-8')

    if a.probe or a.probe_street:
        stem = 'probe_street' if a.probe_street else 'probe_drop'
        cfg_lines = build_probe_street_cfg() if a.probe_street else build_probe_cfg()
        (base_dir / f'{stem}.cfg').write_text('\n'.join(cfg_lines) + '\n', encoding='utf-8')
        st, dt = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, GAME, home_dir, f'{stem}.cfg', BEAUCLAIR, timeout=240)
        shutil.copy2(base_dir / 'qconsole.log', out / f'{stem}.log')
        print(f'{stem}: {st} in {dt:.1f}s')
        for line in (out / f'{stem}.log').read_text(encoding='utf-8', errors='replace').splitlines():
            if any(k in line for k in ('T_', 'maps/w3_city.bsp', 'swing', 'stormtrooper', 'ERROR')):
                print(' ', line)
        rend = [
            'seta cl_videoCodec h264', 'seta cl_videoGPU 1', f'seta cl_aviFrameRate {FPS}',
            f'demo {stem}', 'wait 8', f'video {stem}',
        ]
        (base_dir / 'render.cfg').write_text('\n'.join(rend) + '\n', encoding='utf-8')
        st2, dt2 = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, GAME, home_dir, 'render.cfg', BEAUCLAIR,
                              timeout=240, until=f'to videos/{stem}.')
        print(f'{stem} render: {st2} in {dt2:.1f}s')
        vids = sorted((base_dir / 'videos').glob(f'{stem}*.*'), key=lambda p: p.stat().st_size)
        if vids:
            mp4 = out / f'{stem}.mp4'
            shutil.copy2(vids[-1], mp4)
            subprocess.run([
                'ffmpeg', '-y', '-v', 'error', '-i', str(mp4),
                '-vf', 'fps=0.75,scale=426:-1,tile=4x5', '-frames:v', '1', str(out / f'{stem}_sheet.jpg'),
            ], check=True)
            print(f'{stem} sheet: {out / f"{stem}_sheet.jpg"}')
        return

    if a.record or a.render_only:
        stem = 'one_take'
        if not a.render_only:
            (base_dir / 'one_take.cfg').write_text('\n'.join(build_one_take_cfg()) + '\n', encoding='utf-8')
            # Record at fast 640x360 (bit-exact identical .dm_26 under fixedtime 16), then render at full 1280x720 60fps!
            rec_extra = BEAUCLAIR + ['r_customwidth', '640', 'r_customheight', '360']
            st, dt = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, GAME, home_dir, 'one_take.cfg', rec_extra, timeout=420)
            shutil.copy2(base_dir / 'qconsole.log', out / 'one_take_record.log')
            print(f'One-take record: {st} in {dt:.1f}s')
            for line in (out / 'one_take_record.log').read_text(encoding='utf-8', errors='replace').splitlines():
                if any(k in line for k in ('T_', 'maps/w3_city.bsp', 'Grapple', 'Spawned', 'Spear', 'hurled', 'BLADEMODE', 'ERROR')):
                    print(' ', line)

        for old in (base_dir / 'videos').glob(f'{stem}*.*') if (base_dir / 'videos').exists() else []:
            old.unlink()
        rend = [
            'seta s_khz 44',
            'seta cl_videoCodec h264', 'seta cl_videoGPU 1', f'seta cl_aviFrameRate {FPS}',
            'seta cg_thirdPerson 1', 'seta cg_thirdPersonRange 105', 'seta cg_fov 93',
            'seta cg_draw2D 0',
            'seta cg_bladeModeTint 1', 'seta cg_bladeModeGuide 1', 'seta cg_bladeModeCamSide 4', 'seta cg_bladeModeDemoScale 4.2',
            f'seta cg_evaCockpitCutin {cockpit_val}', 'seta cg_evaSaberColor 1', 'seta cg_evaSpearCam 1',
            'seta cg_gore 2', 'seta cg_goreSaber 1', 'seta cg_ghoul2Marks 0',
            'seta timescale 0.02',
            f'demo {stem}', 'wait 2', 'seta timescale 1', f'video {stem}',
        ]
        (base_dir / 'render.cfg').write_text('\n'.join(rend) + '\n', encoding='utf-8')
        st2, dt2 = run_client(bin_dir / 'xenjk.x86_64.exe', bin_dir, GAME, home_dir, 'render.cfg', BEAUCLAIR,
                              timeout=600, until=f'to videos/{stem}.')
        print(f'One-take render: {st2} in {dt2:.1f}s')
        vids = sorted((base_dir / 'videos').glob(f'{stem}*.*'), key=lambda p: p.stat().st_size)
        if vids:
            raw_mp4 = out / 'one_take_raw.mp4'
            shutil.copy2(vids[-1], raw_mp4)
            # Re-encode clean faststart H.264 + 44.1 kHz AAC studio audio with gentle peak limiter (zero clipping!)
            final_mp4 = out / 'one_take_gameplay.mp4'
            preview_mp4 = out / 'one_take_preview.mp4'
            # Trim 0.58s startup canopy settle & 0.75s demo-end menu frames so the clip is spotless frame 0 -> final frame!
            raw_dur = float(subprocess.check_output([
                'ffprobe', '-v', 'error', '-show_entries', 'format=duration', '-of', 'csv=p=0', str(raw_mp4),
            ], text=True).strip())
            trim_dur = max(1.0, raw_dur - 1.33)
            subprocess.run([
                'ffmpeg', '-y', '-v', 'error', '-ss', '0.58', '-i', str(raw_mp4), '-t', f'{trim_dur:.3f}',
                '-c:v', 'libx264', '-preset', 'medium', '-crf', '18', '-pix_fmt', 'yuv420p',
                '-c:a', 'aac', '-b:a', '192k', '-ar', '44100', '-ac', '2',
                '-af', 'alimiter=limit=0.92:level=false', '-movflags', '+faststart', str(final_mp4),
            ], check=True)
            subprocess.run([
                'ffmpeg', '-y', '-v', 'error', '-i', str(final_mp4),
                '-vf', 'scale=512:-2,fps=15',
                '-c:v', 'libx264', '-preset', 'fast', '-crf', '24',
                '-c:a', 'aac', '-b:a', '128k', '-ar', '44100',
                str(preview_mp4),
            ], check=True)
            dur = float(subprocess.check_output([
                'ffprobe', '-v', 'error', '-show_entries', 'format=duration', '-of', 'csv=p=0', str(final_mp4),
            ], text=True).strip())
            print(f'Final one-take video: {final_mp4} ({dur:.2f}s, {final_mp4.stat().st_size // 1024} KB)')
            print(f'Preview video: {preview_mp4}')
            # Create two high-res 4x4 contact sheets covering the entire clip (first half & second half)
            half = dur * 0.5
            subprocess.run([
                'ffmpeg', '-y', '-v', 'error', '-ss', '0', '-t', f'{half:.2f}', '-i', str(final_mp4),
                '-vf', f'fps={16.0 / max(1.0, half):.3f},scale=480:-2,tile=4x4', '-frames:v', '1',
                str(out / 'one_take_sheet_part1.jpg'),
            ], check=True)
            subprocess.run([
                'ffmpeg', '-y', '-v', 'error', '-ss', f'{half:.2f}', '-i', str(final_mp4),
                '-vf', f'fps={16.0 / max(1.0, dur - half):.3f},scale=480:-2,tile=4x4', '-frames:v', '1',
                str(out / 'one_take_sheet_part2.jpg'),
            ], check=True)
            print(f'Sheets: {out / "one_take_sheet_part1.jpg"} & {out / "one_take_sheet_part2.jpg"}')


if __name__ == '__main__':
    main()
