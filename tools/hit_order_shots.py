#!/usr/bin/env python3
"""In-game pictures of the hit-order cases (sv_g2HitOrder): a private localhost dedicated server from a fixture build
runs the game lab's held scenes (`hitorder show`, codemp/game/g_hitorder.c), and the installed client joins it as a
spectator and takes screenshots.

    python tools/hit_order_shots.py --build .codex-research/<build> --spots <situations run dir> --out <dir>

Each case is placed at a spot where the situations run stood its target (HITORDER_BEGIN from=, and for the corner
case a map where HITORDER_CORNER found a wall end). Two bots are held (bot_movebench_hold 1) in their real
animations; for the corpse case one is really killed and its body moved, so the client draws the same model in the same
animation the server traces. `hitorder show shoot` picks the shot where the two settings differ most in the way the case is about and
draws it: white the shot, orange stock's hit point, blue the fix's, yellow the boxes. The server engine must carry
sv_g2HitOrder; the client is the installed xenjk.x86.exe (it only draws), run through the shared game lock,
hidden, muted, without the mouse, from a private home.
"""
import argparse
import json
import os
from pathlib import Path
import re
import secrets
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from staged_binary import stage_binary  # noqa: E402
from bot_test_runner import rcon_send  # noqa: E402
from strafe_fixture_runner import spawn_without_crash_dialogs  # noqa: E402
from world_retention import drop_staging, require_free  # noqa: E402
from hit_order_lab import assets_dir  # noqa: E402

CASES = ['endpoint', 'touch', 'corner', 'damage', 'corpse']   # corpse last: its bot is not brought back
VIEWS = ['side', 'eye', 'top']   # also 'tri': close on the triangle stock's hit came from (endpoint, damage)
# the shared game-client lock lives in the main checkout's research folder (a worktree is .claude/worktrees/<name>)
MAIN = ROOT.parents[2] if ROOT.parent.name == 'worktrees' else ROOT
GAME_LOCK = MAIN / '.codex-research/anime-batch-20261030/scripts/game_lock.py'


def spots(run_dir):
    """map -> list of (from, has_corner) from a situations run's console logs."""
    found = {}
    for console in sorted(Path(run_dir).glob('*/console.log')):
        mapname = console.parent.name.replace('hitorder-', '').replace('_', '/', 1)
        cur = None
        for line in console.read_text(errors='replace').splitlines():
            if 'HITORDER_BEGIN' in line:
                m = re.search(r'from=(\S+)', line)
                cur = [tuple(float(x) for x in m.group(1).split(',')), False]
                found.setdefault(mapname, []).append(cur)
            elif 'HITORDER_CORNER wall_normal' in line and cur:
                cur[1] = True
    return found


def steps(cases, settle_place, settle_corpse, debug=False, views=None):
    """The client's sequence once it is in the game: (commands, what to wait for before the next step). Each step is
    handed to the client only when the one before has finished on the server (the lab's search can hold a server
    frame for many seconds, so fixed waits would race it). Waits: ('server', text in the server console after this
    step began), ('client', a pattern in the client log: the lab's replies come back there over rcon, not to the
    server console), ('sleep', seconds)."""
    out = [(['team spectator'], ('sleep', 3)),
           (['com_maxfps 60', 'cg_draw2D 0', 'con_notifytime 0', 'cg_thirdPerson 0', 'cg_fov 90',
            # the owner's config draws every enemy as one model in one colour; the pictures need the model the
            # server traces, in its own skin
            'cg_enemyModel ""', 'cg_enemyColors ""', 'cg_forceModel 0'] +
            (['cg_debugEvents 1'] if debug else []), ('sleep', 1))]
    for case, a, b, origin in cases:
        out.append((['rcon hitorder show place %s %d %d %.1f %.1f %.1f' % ((case, a, b) + tuple(origin))],
                    ('client', 'case=%s from=|HITORDER_SHOW_FAIL' % case)))
        out.append(([], ('sleep', settle_corpse if case == 'corpse' else settle_place)))
        out.append((['rcon hitorder show shoot'], ('client', 'HITORDER_SHOW case=%s |HITORDER_SHOW_FAIL' % case)))
        out.append((['rcon hitorder show draw'], ('client', 'HITORDER_SHOW_DRAWN case=%s|HITORDER_SHOW_FAIL' % case)))
        for view in (views or VIEWS):
            out.append((['rcon hitorder show cam %s' % view], ('client', 'view=%s |HITORDER_SHOW_FAIL' % view)))
            out.append(([], ('sleep', 1.0)))   # the move reaches the client in a snapshot or two
            name = 'ho_%s_%s' % (case, view)
            out.append((['viewpos', 'screenshot_png %s' % name, 'wait 5', 'echo SHOT_%s' % name], ('client', 'SHOT_%s' % name)))
    out.append((['echo SHOTS_DONE', 'wait 30', 'quit'], ('sleep', 0)))
    return out


def step_text(steps):
    return ''.join('// wait: %s %s\n%s\n' % (w[0], w[1], '\n'.join(c)) for c, w in steps)


def client(spec_path):
    """Runs inside the game lock: the hidden client, ESC for the first-spawn menu, then one step file at a time
    (step<k>.cfg, each ending by pointing the client's poll loop at the next)."""
    import renderer_bench as rb
    spec = json.loads(Path(spec_path).read_text())
    home = Path(spec['home'])
    base = home / 'base'
    log = base / 'qconsole.log'
    server_log = Path(spec['server_console'])
    args = [spec['exe'], '+set', 'fs_basepath', spec['assets'], '+set', 'fs_homepath', str(home), '+set', 'fs_game', 'base',
            '+set', 'in_mouse', '0', '+set', 'in_nograb', '1', '+set', 's_mute', '1', '+set', 's_volume', '0',
            '+set', 's_musicvolume', '0', '+set', 'r_fullscreen', '0', '+set', 'r_mode', '-1',
            '+set', 'r_customwidth', str(spec['width']), '+set', 'r_customheight', str(spec['height']),
            '+set', 'com_maxfps', '60', '+set', 'cl_allowDownload', '0', '+set', 'logfile', '2',
            '+set', 'name', 'ShowCam', '+exec', 'shots.cfg']
    plan = [(c, tuple(w)) for c, w in spec['steps']]
    fg = rb.foreground_window()
    proc = rb.client_popen(args, str(Path(spec['exe']).parent))
    t0 = time.time()
    state, k, wait, mark, since = 'connecting', 0, None, 0, 0.0

    def read(p, start=0):
        try:
            return p.read_text(encoding='latin1', errors='replace')[start:]
        except OSError:
            return ''

    def give(n):
        cmds = plan[n][0] + ['set poll "exec step%d; wait 20; vstr poll"' % (n + 2)]
        tmp = base / 'step.tmp'
        tmp.write_text('\n'.join(cmds) + '\n')
        os.replace(tmp, base / ('step%d.cfg' % (n + 1)))   # never a half-written file for the poll loop

    while time.time() - t0 < spec['timeout'] and proc.poll() is None:
        rb.hide_client_windows(proc.pid, fg)
        if state == 'connecting' and 'ClientBegin: 2' in read(server_log):   # the camera, after the bots (0 and 1)
            time.sleep(2)
            import ctypes
            from ctypes import wintypes
            user32 = ctypes.windll.user32

            @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
            def each(hwnd, _):
                pid = wintypes.DWORD()
                user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
                if pid.value == proc.pid and user32.IsWindowVisible(hwnd):
                    user32.PostMessageW(hwnd, 0x0100, 0x1B, 0x00010001)
                    time.sleep(0.05)
                    user32.PostMessageW(hwnd, 0x0101, 0x1B, 0xC0010001)
                return True
            user32.EnumWindows(each, 0)
            state = 'shooting'
            print('in game after %.0f s' % (time.time() - t0), flush=True)
        if state == 'shooting':
            if wait is None:
                mark = len(read(server_log))
                cmark = len(read(log))
                give(k)
                wait, since = plan[k][1], time.time()
                if k == len(plan) - 1:   # the last step quits the client
                    state = 'done'
                    break
            kind, what = wait
            if kind == 'sleep':
                ok = time.time() - since >= what + 0.5   # + the poll loop's interval
            elif kind == 'server':
                ok = re.search(what, read(server_log, mark)) is not None
            else:
                ok = re.search(what, read(log, cmark)) is not None
            if ok:
                k += 1
                wait = None
        time.sleep(0.1)
    # the last step quits the client
    for _ in range(100):
        if proc.poll() is not None:
            break
        time.sleep(0.2)
    if proc.poll() is None:
        rb.stop_client(proc)
    print('client', state, 'step %d of %d' % (k, len(plan)), 'exit', proc.poll(), 'after %.0f s' % (time.time() - t0),
          flush=True)
    return 0 if state == 'done' else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--build', type=Path, help='fixture build dir (holds RelWithDebInfo/)')
    ap.add_argument('--spots', type=Path, help='a situations run of hit_order_lab.py')
    ap.add_argument('--out', type=Path)
    ap.add_argument('--map', default='mp/ffa3')
    ap.add_argument('--port', type=int, default=29340)
    ap.add_argument('--bot', default='tavion')
    ap.add_argument('--cases', default=','.join(CASES))
    ap.add_argument('--views', default=','.join(VIEWS))
    ap.add_argument('--width', type=int, default=1600)
    ap.add_argument('--height', type=int, default=900)
    ap.add_argument('--settle-place', type=float, default=2.0, help='seconds after placing, before shooting')
    ap.add_argument('--settle-corpse', type=float, default=4.0, help='the same for the corpse (its death animation)')
    ap.add_argument('--timeout', type=int, default=600)
    ap.add_argument('--debug', action='store_true', help='cg_debugEvents 1 in the client (names every event)')
    ap.add_argument('--client', type=Path, help=argparse.SUPPRESS)
    args = ap.parse_args()
    if args.client:
        return client(args.client)

    assets = assets_dir()
    build = args.build / 'RelWithDebInfo'
    found = spots(args.spots).get(args.map)
    if not found:
        sys.exit('no HITORDER_BEGIN spots for %s in %s' % (args.map, args.spots))
    corner = next((f for f, c in found if c), None)
    plain = found[0][0]
    cases = []
    for case in args.cases.split(','):
        origin = corner if case == 'corner' else plain
        if origin is None:
            print('skipped %s: no wall end was found on %s' % (case, args.map))
            continue
        cases.append((case, 0, 1, origin))

    require_free(Path(os.environ.get('LOCALAPPDATA', '')) / 'xenjk-play')
    stamp = time.strftime('%Y%m%d-%H%M%S')
    s = Path(os.environ['LOCALAPPDATA']) / 'xenjk-play' / ('hitshots-' + stamp)
    sbase = s / 'server/base'
    sbase.mkdir(parents=True)
    stage_binary(build / 'openjkded.x86.exe', s / 'openjkded.x86.exe')
    stage_binary(build / 'jampgamex86.dll', sbase / 'jampgamex86.dll')
    pw = secrets.token_hex(8)
    settings = dict(sv_maxclients=4, sv_pure=0, g_gametype=0, g_doWarmup=0, timelimit=0, fraglimit=0, bot_enable=1,
                    bot_minplayers=0, g_forcerespawn=0, g_log='games.log', g_logSync=1, rconpassword=pw,
                    sv_g2HitOrder=0, sv_cheats=1 if args.debug else 0, sv_master1='', sv_master2='', sv_master3='', sv_master4='', sv_master5='')
    # bots first, so they are clients 0 and 1 and the camera is not client 0
    setup = [(1000, 'addbot %s 1 free 0 ShowA' % args.bot), (1500, 'addbot %s 1 free 0 ShowB' % args.bot)]
    (sbase / 'shots.cfg').write_text('\n'.join('set %s "%s"' % kv for kv in settings.items()) +
                                     '\n%s %s\n' % ('devmap' if args.debug else 'map', args.map) +''.join('botat %d %s\n' % sc for sc in setup))
    log = (s / 'console.log').open('xb')
    server = spawn_without_crash_dialogs(
        [str(s / 'openjkded.x86.exe'), '+set', 'fs_basepath', str(assets), '+set', 'fs_homepath', str(s / 'server'),
         '+set', 'fs_game', 'base', '+set', 'dedicated', '1', '+set', 'net_ip', '127.0.0.1',
         '+set', 'net_port', str(args.port), '+exec', 'shots.cfg'], cwd=s, stdout=log, stderr=subprocess.STDOUT,
        creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0), env={k.upper(): v for k, v in os.environ.items()})
    result = 'server_failed'
    try:
        deadline = time.time() + 90
        while time.time() < deadline and server.poll() is None:
            if 'ShowB' in (s / 'console.log').read_text(errors='replace'):
                break
            time.sleep(1)
        else:
            raise SystemExit('the server did not bring up its bots')
        time.sleep(3)
        home = s / 'client'
        (home / 'base').mkdir(parents=True)
        (home / 'base' / 'shots.cfg').write_text(
            'rconpassword "%s"\nconnect 127.0.0.1:%d\nset poll "exec step1; wait 20; vstr poll"\nvstr poll\n' % (pw, args.port))
        spec = dict(server_console=str(s / 'console.log'), home=str(home), exe=str(assets / 'xenjk.x86.exe'), assets=str(assets), width=args.width,
                    height=args.height, timeout=args.timeout,
                    steps=steps(cases, args.settle_place, args.settle_corpse, args.debug, args.views.split(',')))
        spec_path = s / 'client_spec.json'
        spec_path.write_text(json.dumps(spec))
        rc = subprocess.call([sys.executable, '-I', str(GAME_LOCK), sys.executable, str(Path(__file__).resolve()),
                              '--client', str(spec_path)])
        result = 'done' if rc == 0 else 'client_failed'
    finally:
        rcon_send(args.port, pw, 'quit', timeout=1)
        for _ in range(40):
            if server.poll() is not None:
                break
            time.sleep(.25)
        if server.poll() is None:
            server.kill()
        log.close()
    dest = args.out
    dest.mkdir(parents=True, exist_ok=True)
    (dest / 'console.log').write_bytes((s / 'console.log').read_bytes())
    clog = s / 'client/base/qconsole.log'
    if clog.exists():   # kept without the rcon password
        dest.joinpath('client_qconsole.log').write_text(clog.read_text(encoding='latin1', errors='replace').replace(pw, '<rcon>'))
    (dest / 'steps.cfg').write_text(step_text(steps(cases, args.settle_place, args.settle_corpse, args.debug, args.views.split(','))))
    shots = sorted((s / 'client/base/screenshots').glob('*.png'))
    for p in shots:
        (dest / p.name).write_bytes(p.read_bytes())
    drop_staging(s, dest, 'console.log')
    print(json.dumps(dict(result=result, shots=[p.name for p in shots], out=str(dest))))
    return 0 if result == 'done' else 1


if __name__ == '__main__':
    sys.exit(main())
