"""What a Bot2 bot knew, decided and did at a moment of a match, from the tick log (bot_tickLog 1) and the console log.

    python tools/bot_lookup.py <home/base folder> --bot lune --at 0:19 [--span 3]
    python tools/bot_lookup.py <home/base folder> --bot 2 --from 0:17 --to 0:23 [--raw] [--cols speed,shot,...]
    python tools/bot_lookup.py <home/base folder> --list

Times are match time (0 = matchstart; without one, --zero gives the level time in ms that counts as 0). --bot takes a
client number, or part of the bot's name or model. The default view is one line per change of what the bot was doing,
with the console's events for that bot between them. --raw prints every tick (24 ms) instead.

Columns of the tick log: codemp/game/bot2_ticklog.c. goal/obj are where the errand and the movement were headed;
mf,mr,mu are the movement's own keys and f,r,u the keys sent, so a difference is the layer above taking over (over=).
"""
import argparse
import collections
import csv
import math
import re
import sys
from pathlib import Path

POWERS = {0: 'heal', 1: 'jump', 2: 'speed', 3: 'push', 4: 'pull', 8: 'rage', 9: 'protect', 10: 'absorb', 11: 'team_heal',
          12: 'energize', 13: 'drain', 14: 'sight'}
WEAPONS = {1: 'stun', 2: 'melee', 3: 'saber', 4: 'pistol', 5: 'blaster', 6: 'disruptor', 7: 'bowcaster', 8: 'repeater', 9: 'demp2',
           10: 'golan', 11: 'rocket', 12: 'thermal', 13: 'mine', 14: 'detpack', 15: 'concussion', 16: 'old_pistol'}
SHOT = {'fired': 'pressed fire', 'unseen': 'no view', 'range': 'too far', 'weapon': 'weapon not ready', 'blocked': 'something in the way',
        'moving': 'turned for its movement', 'refire': 'reloading', 'engage': 'engage wait', 'pace': 'pacing', 'gate': 'splash rule',
        'align': 'still aiming', 'self': 'would hit itself', 'other': 'target dead or none', 'saber': 'saber out', 'no_gun': 'no gun worth it', 'no_solution': 'no aim solution', '-': 'not trying'}
NOISE = re.compile(r'\[(SPIKE|BUDGET|REROUTE|ROUTE|GRAPH|MOMENTUM|PARITY|STATE|GUEST\w*)\]|event=(walk|parity)|reason=(deferred_none|objective\b)|'
                   r'CARRY_SAMPLE|KEEP_SEQUENCE|PRESHOT|ITEM_SEEN|GUEST_HOP|OUTCOME|event=plan edge=none reason=none')


def clock(text):
    m = re.fullmatch(r'(?:(\d+):)?(\d+(?:\.\d+)?)', text)
    if not m:
        raise argparse.ArgumentTypeError('a time is m:ss, m:ss.s or seconds')
    return int(m[1] or 0) * 60 + float(m[2])


def show(s):
    return '%d:%05.2f' % (int(s) // 60, s % 60)


def powers(mask, but=()):
    return '+'.join(n for b, n in POWERS.items() if int(mask) >> b & 1 and n not in but) or '-'


def bots(base, log):
    """client -> (name, model)"""
    models, name = {}, None
    for f in (base / 'scripts').glob('*.bot'):
        for line in f.read_text(encoding='latin-1').splitlines():
            w = line.split()
            if len(w) > 1 and w[0] == 'name':
                name = w[1]
            elif len(w) > 1 and w[0] == 'model':
                models[name] = w[1]
    return {int(c): (n, models.get(n, '')) for n, c in re.findall(r'Bot2 AI initialized for (\S+) \(Slot (\d+)\)', log)}


def events(log, client):
    """(level, text) of the console lines about a client; a line without a level gets the last one seen."""
    out, level = [], 0
    for line in log.splitlines():
        line = re.sub(r'^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d ', '', line)
        m = re.search(r'\blevel=(\d+)', line)
        if m:
            level = int(m[1])
        if NOISE.search(line):
            continue
        who = re.findall(r'\bclient=(\d+)', line)
        if line.startswith('[DEFENDER]') and len(who) > 1 and int(who[-1]) != client:
            continue
        k = re.match(r'Kill: (\d+) (\d+) \d+: (.*)', line)
        item = re.match(r'Item: (\d+) (\S+)', line)
        if k and client in (int(k[1]), int(k[2])):
            out.append((level, 'KILL ' + k[3]))
        elif item and int(item[1]) == client:
            out.append((level, 'PICKUP ' + item[2]))
        elif line.startswith('[HURT]') and re.search(r'\b(client|by)=%d\b' % client, line):
            out.append((level, line))
        elif re.search(r'\bclient=%d\b' % client, line):
            out.append((level, line))
    return out


def brief(text, names):
    who = lambda n: names.get(int(n), ('client %s' % n, ''))[0]
    f = dict(re.findall(r'(\w+)=(\S+)', text))
    if text.startswith('[HURT]'):
        return 'HURT %s by %s with %s: raw %s, took %s health and %s armor, %s left%s' % (
            who(f['client']), who(f['by']) if f['by'] != '-1' else 'the world', f['mod'].replace('MOD_', '').lower(), f['raw'], f['take'], f['armor'], f['health'],
            ', with ' + powers(f['powers'], ('jump', 'speed')) + ' on' if powers(f['powers'], ('jump', 'speed')) != '-' else '')
    if text.startswith('[MOVE]') and 'event' in f:
        kind = re.search(r'\bkind=(\w+)', text)
        return 'MOVE %s %s %s%s' % (f['event'], f.get('edge', ''), f.get('reason', ''), ' kind=' + kind[1] if kind else '')
    who_all = re.findall(r'\bclient=(\d+)', text)
    about = ' (about %s)' % who(who_all[0]) if len(who_all) > 1 and who_all[0] != who_all[-1] else ''
    text = re.sub(r'\[DEFENDER\] |\blevel=\d+ |\brole=\w+ | ?\bclient=\d+', '', text)
    return text[:230] + about


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('base', type=Path)
    ap.add_argument('--log', help='the tick log, default the newest in bot2-play')
    ap.add_argument('--bot')
    ap.add_argument('--at', type=clock)
    ap.add_argument('--span', type=float, default=3, help='seconds either side of --at')
    ap.add_argument('--from', dest='start', type=clock)
    ap.add_argument('--to', type=clock)
    ap.add_argument('--zero', type=int)
    ap.add_argument('--raw', action='store_true')
    ap.add_argument('--cols', default='job,over,shot,shot_why,target_dist,speed,x,y,z,plan,stage,mf,mr,mu,f,r,u,buttons,hp,force')
    ap.add_argument('--list', action='store_true')
    a = ap.parse_args()
    base = a.base if (a.base / 'bot2-play').is_dir() else a.base / 'base'
    log = (base / 'qconsole.log').read_text(encoding='latin-1').replace('\r', '')
    names = bots(base, log)
    if a.list or not a.bot:
        for c, (n, m) in sorted(names.items()):
            print(c, n, m)
        return
    pick = [c for c, (n, m) in names.items() if a.bot == str(c)] or \
           [c for c, (n, m) in names.items() if a.bot.lower() in (n + ' ' + m).lower()]
    if len(pick) != 1:
        sys.exit('--bot %s matches %s; use a client number from --list' % (a.bot, [names[c] for c in pick] or 'nobody'))
    client = pick[0]
    start = re.search(r'MATCH_START level=(\d+)', log)
    zero = a.zero if a.zero is not None else int(start[1]) if start else 0
    if a.at is not None:
        lo, hi = a.at - a.span, a.at + a.span
    elif a.start is not None and a.to is not None:
        lo, hi = a.start, a.to
    else:
        sys.exit('give --at, or --from and --to')
    ticks = Path(a.log) if a.log else max((base / 'bot2-play').glob('*-ticks.csv'), key=lambda p: p.stat().st_mtime, default=None)
    if not ticks:
        sys.exit('no tick log in %s: the match ran without bot_tickLog 1' % (base / 'bot2-play'))
    with open(ticks, encoding='latin-1', newline='') as f:
        rows = [r for r in csv.DictReader(f) if r['client'] == str(client) and r['cweapon'] and lo <= (int(r['t']) - zero) / 1000 <= hi]
    if not rows:
        sys.exit('no ticks of client %d between %s and %s' % (client, show(max(lo, 0)), show(hi)))
    print('%s (%s), client %d, %s to %s, %d ticks from %s' % (*names[client], client, show(max(lo, 0)), show(hi), len(rows), ticks.name))
    if a.raw:
        cols = a.cols.split(',')
        print('  '.join(['time'] + cols))
        for r in rows:
            print('  '.join([show((int(r['t']) - zero) / 1000)] + [r[c] for c in cols]))
        return
    out = []
    i = 0
    # A shot decision that flips for under 100 ms does not start a line: it is counted in the summary below the lines.
    runs = []
    for r in rows:
        if runs and (runs[-1][0], runs[-1][1]) == (r['shot'], r['shot_why']):
            runs[-1][2].append(r)
        else:
            runs.append([r['shot'], r['shot_why'], [r]])
    for k, (shot, why, part) in enumerate(runs):
        if shot != 'fired' and k and int(part[-1]['t']) - int(part[0]['t']) < 100:
            prev = runs[k - 1][2][-1]
            for r in part:
                r['line_shot'], r['line_why'] = prev.get('line_shot', prev['shot']), prev.get('line_why', prev['shot_why'])
            if prev['shot'] == 'fired':
                for r in part:
                    r['line_shot'], r['line_why'] = shot, why
    for r in rows:
        r.setdefault('line_shot', r['shot'])
        r.setdefault('line_why', r['shot_why'])
    # A hit starts a line: health or shield down by 3 or more since the tick before (Force drains and decay are 1).
    hits = 0
    for k, r in enumerate(rows):
        if k and max(int(rows[k - 1][c]) - int(r[c]) for c in ('hp', 'armor')) >= 3:
            hits += 1
        r['hit'] = hits
    key = lambda r: (r['job'], r['over'], r['line_shot'], r['line_why'], r['target'], float(r['speed']) < 60, r['plan'], r['stage'], r['powers'], r['generic'] != '0', r['hit'])
    while i < len(rows):
        j = i
        while j + 1 < len(rows) and key(rows[j + 1]) == key(rows[i]):
            j += 1
        r, s = rows[i], rows[j]
        ms = int(rows[min(j + 1, len(rows) - 1)]['t']) - int(r['t'])
        moved = collections.Counter((q['f'], q['r'], q['u']) for q in rows[i:j + 1]).most_common(1)[0][0]
        taken = sum((q['f'], q['r'], q['u']) != (q['mf'], q['mr'], q['mu']) for q in rows[i:j + 1])
        goal = math.dist([float(r[c]) for c in 'xyz'], [float(r['goal_' + c]) for c in 'xyz'])
        t = 'target %s at %s%s%s' % (names.get(int(r['target']), ('client ' + r['target'],))[0], r['target_dist'],
                                    ', has the flag' if r['target_flag'] == '1' else '',
                                    ', ' + powers(r['target_powers'], ('jump', 'speed')) if powers(r['target_powers'], ('jump', 'speed')) != '-' else '') \
            if int(r['target']) >= 0 else 'no target'
        out.append((int(r['t']), 0, '%4d ms  %s%s, goal %.0f away | speed %s to %s%s | shot: %s%s | %s | keys %s%s | %s%s | hp %s/%s force %s%s %s%s' % (
            ms, r['job'], ' (%s)' % r['over'] if r['over'] != '-' else '', goal, r['speed'], s['speed'],
            ' STANDING' if float(r['speed']) < 60 and ms >= 100 else '', SHOT.get(r['line_shot'], r['line_shot']),
            ' (%s)' % r['line_why'] if r['line_why'] != '-' else '', t, ','.join(moved),
            ', %d of %d ticks not the movement\'s' % (taken, j - i + 1) if taken else '', r['plan'],
            ' ' + r['stage'] if r['stage'] != '-' else '', r['hp'], r['armor'], r['force'],
            ' to ' + s['force'] if s['force'] != r['force'] else '', powers(r['powers'], ('jump',)),
            ' | absorb: %s, protect: %s' % (r['absorb'], r['protect']) if r['flag'] == '1' and 'absorb' in r else '')))
        i = j + 1
    for level, text in events(log, client):
        if lo <= (level - zero) / 1000 <= hi:
            out.append((level, 1, '    * ' + brief(text, names)))
    for t, _, text in sorted(out, key=lambda e: e[:2]):
        print(show((t - zero) / 1000), text)
    n = len(rows)
    shots = collections.Counter(SHOT.get(r['shot'], r['shot']) for r in rows)
    print('\nOver the window: standing %d%%, mean speed %.0f, shot decision %s' % (
        100 * sum(float(r['speed']) < 60 for r in rows) / n, sum(float(r['speed']) for r in rows) / n,
        ', '.join('%s %d%%' % (k, 100 * v / n) for k, v in shots.most_common())))


if __name__ == '__main__':
    main()
