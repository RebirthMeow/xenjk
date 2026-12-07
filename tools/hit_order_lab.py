#!/usr/bin/env python3
"""Hit-order lab: sv_g2HitOrder 0 against 1 on private localhost dedicated servers.

One world per map. Three bots join, and the game lab command `hitorder 1 2` (codemp/game/g_hitorder.c) runs a few
times as the bots move around, each time at client 1's current spot: a lone target, client 0 alone at the same
spot, the target hugging a nearby wall end, and two overlapping targets, each shot at with disruptor and rocket
grids. The world then quits.

    python tools/hit_order_lab.py --build .codex-research/<build> [--maps mp/ffa3,mp/ctf3] [--out <dir>]
    python tools/hit_order_lab.py --build .codex-research/<build> --live [--maps mp/ctf3,mp/ctf4] [--out <dir>]
    python tools/hit_order_lab.py --report <out dir>

--live plays a capture-the-flag match with eight bots (four a side) and runs `hitorder live` every few seconds:
nothing is moved or posed, so it counts how often the two settings differ in the match as it is played.

The build needs openjkded.x86.exe and jampgamex86.dll (tools/strafe_fixture_build.py). Localhost only; one world at
a time unless --workers says otherwise (at most four).
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timezone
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

FIELDS = ['rays', 'hits0', 'hits1', 'victim_changed', 'endpos_changed', 'fraction_changed', 'off_reference0',
          'off_reference1', 'through_world0', 'through_world1', 'wrong_target0', 'wrong_target1', 'moved_end0',
          'moved_end1', 'moved_far0', 'moved_far1', 'exact_rays', 'exact_wrong0', 'exact_wrong1',
          'exact_farther0', 'exact_farther1', 'lost1', 'corpse_wrong0', 'corpse_wrong1']


def assets_dir():
    for base in (ROOT, ROOT.parents[2] if ROOT.parent.name == 'worktrees' else ROOT):
        p = base / 'game_directory/Jedi Academy/GameData'
        if (p / 'base').is_dir():
            return p
    raise SystemExit('game assets not found under game_directory/Jedi Academy/GameData')


def run_world(i, mapname, args, out, home, build):
    name = 'hitorder-' + mapname.replace('/', '_')
    port = args.port + i
    s = home / name
    base = s / 'server/base'
    base.mkdir(parents=True)
    stage_binary(build / 'openjkded.x86.exe', s / 'openjkded.x86.exe')
    stage_binary(build / 'jampgamex86.dll', base / 'jampgamex86.dll')
    pw = secrets.token_hex(8)
    settings = dict(sv_maxclients=4, sv_pure=0, g_gametype=0, g_doWarmup=0, timelimit=0, fraglimit=0, bot_enable=1,
                    bot_minplayers=0, g_log='games.log', g_logSync=1, rconpassword=pw, sv_g2HitOrder=0,
                    sv_master1='', sv_master2='', sv_master3='', sv_master4='', sv_master5='')
    if args.live:
        settings.update(sv_maxclients=10, g_gametype=8, capturelimit=0)
        setup = [(1000 + 300 * k, 'addbot %s %d %s 0 Live%s%d' % (bot, args.skill, team, team[0].upper(), k))
                 for k, (bot, team) in enumerate(zip([args.bot] * 8, ['red'] * 4 + ['blue'] * 4))]
        setup += [(args.live_start + args.live_every * k, 'hitorder live') for k in range(args.runs)]
    else:
        # client 0 is LabA (the slot0 fixture); the targets are clients 1 and 2
        setup = [(1000 + 500 * k, 'addbot %s 1 free 0 Lab%s' % (args.bot, c)) for k, c in enumerate('ABC')]
        setup += [(6000 + 7000 * k, 'hitorder 1 2 %d %g' % (args.lod, args.protrude)) for k in range(args.runs)]
    assert len(setup) <= 32, 'botat holds at most 32 pending commands'
    (base / 'lab.cfg').write_text('\n'.join('set %s "%s"' % kv for kv in settings.items()) + '\nmap %s\n' % mapname +
                                  ''.join('botat %d %s\n' % sc for sc in setup))
    log = (s / 'console.log').open('xb')
    began = time.time()
    p = spawn_without_crash_dialogs(
        [str(s / 'openjkded.x86.exe'), '+set', 'fs_basepath', str(args.assets), '+set', 'fs_homepath', str(s / 'server'),
         '+set', 'fs_game', 'base', '+set', 'dedicated', '1', '+set', 'net_ip', '127.0.0.1', '+set', 'net_port', str(port),
         '+exec', 'lab.cfg'], cwd=s, stdout=log, stderr=subprocess.STDOUT,
        creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0), env={k.upper(): v for k, v in os.environ.items()})
    result = 'timeout'
    deadline = time.time() + args.timeout
    while time.time() < deadline:
        if p.poll() is not None:
            result = 'exited'
            break
        console = (s / 'console.log').read_text(errors='replace')
        if console.count('HITORDER_DONE') >= args.runs:
            result = 'done'
            break
        if 'hitorder: ' in console or "Error: Bot '" in console:
            result = 'setup_failed'
            break
        time.sleep(1)
    rcon_send(port, pw, 'quit', timeout=1)
    for _ in range(40):
        if p.poll() is not None:
            break
        time.sleep(.25)
    if p.poll() is None:
        p.kill()
    log.close()
    dest = out / name
    dest.mkdir(parents=True)
    (dest / 'console.log').write_bytes((s / 'console.log').read_bytes())
    cfg = (base / 'lab.cfg').read_text()   # kept without the run's rcon password
    (dest / 'lab.cfg').write_text(''.join(l for l in cfg.splitlines(True) if not l.startswith('set rconpassword ')))
    drop_staging(s, dest, 'console.log')
    return dict(world=name, result=result, seconds=round(time.time() - began, 1))


def report(out):
    totals = {}
    examples = []
    lines = []
    live = {}
    for console in sorted(Path(out).glob('*/console.log')):
        mapname = console.parent.name.replace('hitorder-', '')
        for line in console.read_text(errors='replace').splitlines():
            line = line[line.find('HITORDER_'):] if 'HITORDER_' in line else line   # drop the log's time stamp
            if line.startswith('HITORDER_RESULT'):
                kv = dict(re.findall(r'(\w+)=(\S+)', line))
                fixture = re.sub(r'_?\d+$', '', kv['fixture'])
                key = (fixture, kv['weapon'])
                t = totals.setdefault(key, dict.fromkeys(FIELDS, 0))
                for f in FIELDS:
                    t[f] += int(kv.get(f, 0))
                t['moved_max0'] = max(t.get('moved_max0', 0.0), float(kv['moved_max0']))
                t['moved_max1'] = max(t.get('moved_max1', 0.0), float(kv['moved_max1']))
            elif line.startswith('HITORDER_LIVE '):
                kv = dict(re.findall(r'(\w+)=(\S+)', line))
                t = live.setdefault((mapname, kv['weapon']), {})
                for k, v in kv.items():
                    if v.isdigit():
                        t[k] = t.get(k, 0) + int(v)
                t['samples'] = t.get('samples', 0) + 1
            elif line.startswith('HITORDER_EXAMPLE'):
                examples.append('%s %s' % (mapname, line))
            elif line.startswith(('HITORDER_CORNER', 'HITORDER_BEGIN', 'HITORDER_OVERLAP', 'HITORDER_SCENE')):
                lines.append('%s %s' % (mapname, line))
    print('| fixture | weapon | shots | target hit, 0 | target hit, 1 | victim changed | end point changed '
          '| fraction changed | off reference, 0 | off reference, 1 | through world, 0 | through world, 1 '
          '| farther target, 0 | farther target, 1 | end point off the victim, 0 | end point off the victim, 1 '
          '| over 16 u off, 0 | over 16 u off, 1 | exact reference hits a target | off exact, 0 | off exact, 1 '
          '| farther body on the centre line, 0 | farther body on the centre line, 1 '
          '| stock hit lost by the fix | farther target a corpse, 0 | farther target a corpse, 1 '
          '| largest offset u, 0 | largest offset u, 1 |')
    print('|' + '---|' * 28)
    for (fixture, weapon), t in sorted(totals.items()):
        print('| %s | %s | %s | %.0f | %.0f |' % (fixture, weapon, ' | '.join(str(t[f]) for f in FIELDS),
                                              t['moved_max0'], t['moved_max1']))
    if live:
        print()
        print('| map | weapon | samples | pairs in sight | shots | victim changed | of which stock hit a corpse '
              '| centre line hits a body | off it, 0 | off it, 1 | end point over 16 u off the body, 0 | ..., 1 '
              '| body part shots | body part differs, 0 | ..., 1 | head or not differs, 0 | ..., 1 |')
        print('|' + '---|' * 17)
        for (m, w), t in sorted(live.items()):
            print('| %s | %s | %d | %d | %d | %d | %d | %d | %d | %d | %d | %d | %d | %d | %d | %d | %d |' % (
                m, w, t['samples'], t.get('pairs', 0), t.get('shots', 0), t.get('victim_changed', 0),
                t.get('stock_hit_corpse', 0), t.get('exact_rays', 0), t.get('exact_wrong0', 0),
                t.get('exact_wrong1', 0), t.get('end_off_body0', 0), t.get('end_off_body1', 0),
                t.get('loc_shots', 0), t.get('loc_diff0', 0), t.get('loc_diff1', 0),
                t.get('head_diff0', 0), t.get('head_diff1', 0)))
    print()
    for line in lines:
        print(line)
    print()
    for line in examples:
        print(line)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--build', type=Path)
    ap.add_argument('--maps', default='mp/ffa3,mp/ctf3,mp/ctf4')
    ap.add_argument('--bot', default='tavion')
    ap.add_argument('--runs', type=int, default=3, help='hitorder commands per world, 7 s apart')
    ap.add_argument('--lod', type=int, default=0, help='g_g2TraceLod, 0 by default as in the game')
    ap.add_argument('--protrude', type=float, default=8.0, help='corner fixture: units of box past the wall end')
    ap.add_argument('--port', type=int, default=29300)
    ap.add_argument('--workers', type=int, default=1)
    ap.add_argument('--timeout', type=int, default=600)
    ap.add_argument('--live', action='store_true', help='sample a bot CTF match instead of the fixtures')
    ap.add_argument('--skill', type=int, default=4, help='--live: bot skill')
    ap.add_argument('--live-start', type=int, default=20000, help='--live: level ms of the first sample')
    ap.add_argument('--live-every', type=int, default=8000, help='--live: ms between samples')
    ap.add_argument('--out', type=Path)
    ap.add_argument('--report', type=Path, help='summarise an existing output directory and exit')
    args = ap.parse_args()
    if args.report:
        report(args.report)
        return
    if not args.build:
        raise SystemExit('--build is required')
    args.workers = max(1, min(args.workers, 4))
    build = (args.build / 'RelWithDebInfo').resolve()
    args.assets = assets_dir()
    stamp = datetime.now(timezone.utc).strftime('%Y%m%d-%H%M%S')
    out = (args.out or ROOT / '.codex-research' / ('hitorder-' + stamp)).resolve()
    home = Path(os.environ['LOCALAPPDATA']) / 'xenjk-play' / ('hitorder-' + stamp)
    require_free(home)
    require_free(out)
    home.mkdir(parents=True)
    out.mkdir(parents=True, exist_ok=True)
    maps = args.maps.split(',')
    with ThreadPoolExecutor(args.workers) as ex:
        results = list(ex.map(lambda a: run_world(a[0], a[1], args, out, home, build), enumerate(maps)))
    for r in results:
        print(r)
    try:
        home.rmdir()
    except OSError:
        print('staging kept: %s' % home)
    report(out)


if __name__ == '__main__':
    main()
