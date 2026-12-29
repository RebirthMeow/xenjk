"""Full bot matches, several at once, faster than real time, with one report.

    python tools/bot_match.py                                   4 matches of 20 minutes of the installed Kejim bot game
    python tools/bot_match.py --dll path\\to\\jampgamex86_64.dll --set bot_x=1      a build and settings to try
    python tools/bot_match.py ... --against NAME                the same, next to an earlier run's numbers
    python tools/bot_match.py --moment NAME 2 7:28              what everybody did in match 2 around 7:28
    python tools/bot_match.py --report NAME                     the report again

The game is bot2-server/kejim.cfg as installed (its settings, seed graph and bot files) with a red camper added: 8 bots, no people.
The game step stays 8 ms at any speed and the bots' budgets count work, not time, so a busy computer only makes a match slower.
Matches still differ: they part at the first random choice. A run goes to .codex-research/bot-match/NAME: report.txt, summary.json and per match the log and the tick table,
compressed. Localhost only, at most four matches at once, none under 20 GB free.
"""
import argparse, csv, gzip, io, json, math, os, re, secrets, shutil, subprocess, sys, time
from collections import Counter, defaultdict
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
from world_retention import require_free  # noqa: E402

GD = Path(os.environ.get('XENJK_GAMEDATA') or ROOT / 'game_directory' / 'Jedi Academy' / 'GameData')
SRV = GD / 'bot2-server'
OUT = ROOT / '.codex-research' / 'bot-match'
NAMES = ['Judy', 'Wesker', 'Lune', 'Aiba', 'Reze', 'Yuffie', 'Cloud', 'Power']
START = 7000            # level time of the match start; match i starts STEP later, so the openings differ
STEP = 96
STAND = {'1': (152, -1160), '2': (2464, 5312)}   # by team: 1 red, 2 blue; Kejim's, another map's are read from its log
ERRORS = re.compile(r'unhandled|access violation|ERROR:|unknown cmd|Hunk_Alloc failed|G_Spawn: no free', re.I)
# name, words, better direction (-1 fewer, 1 more, 0 only for information)
METRICS = [
    ('captures', 'captures, both teams', 0), ('kills', 'kills', 0),
    ('falls_own', 'falls by a bot\'s own move', -1), ('falls_knocked', 'falls after a hit, pull or bump', 0),
    ('still_s', 'seconds standing still, over 1.2 s at a time', -1), ('blocked_s', 'seconds stopped with no way on (path refused)', -1),
    ('pushing_s', 'seconds pressing keys and going nowhere', -1), ('close_ignored', 'enemy close by, not hurt within 1.5 s, times', -1),
    ('golan_held_s', 'seconds holding a golan shot at 300-800 units', -1), ('item_wait_s', 'seconds waiting on an empty item spot', -1),
    ('flag_down_s', 'seconds a flag lay dropped, over 4 s at a time', -1), ('self_damage', 'damage to themselves', 0),
]


def clock(t, start):
    s = max(0, t - start) // 1000
    return '%d:%02d' % (s // 60, s % 60)


def opened(path):
    path = Path(path)
    if not path.exists():
        return io.TextIOWrapper(gzip.open(str(path) + '.gz'), encoding='utf-8', errors='replace')
    return open(path, encoding='utf-8', errors='replace')


def files(world):
    base = Path(world) / 'base'
    ticks = sorted(base.glob('bot2-play/*ticks.csv*'))
    return base / 'qconsole.log', Path(str(ticks[0]).removesuffix('.gz')) if ticks else None


def config(a, i, password):
    text = Path(a.cfg).read_text()
    sets = ''.join('set %s "%s"\n' % tuple(kv.split('=', 1)) for kv in a.set)
    sets += 'set rconpassword "%s"\nset bot_tickLog "1"\nset bot_startHold "1"\n' % password
    assert text.count('devmap mp/ctf_kejim') == 1
    name = a.map[i % len(a.map)] if a.map else 'mp/ctf_kejim'
    if name != 'mp/ctf_kejim':   # Kejim's hand-picked spots mean nothing there: by formula (bot_autoSpots)
        text = re.sub(r'(?m)^set bot_(defender|chaser|camper)2?(Posts?|MineSpots|AmbushPosts) .*\n', '', text)
        sets = 'set bot_autoSpots "1"\n' + sets
    text = text.replace('devmap mp/ctf_kejim', sets + 'devmap ' + name)
    text = re.sub(r'(?m)^botat \d+ (defenderpost|matchstart)\b.*\n?', '', text)
    start = START + i * STEP
    lines = ['botat 5500 adddefender red camper']
    if a.rate > 1:
        lines += ['botat 6000 timescale %d' % a.rate, 'botat 6000 sv_fps %d' % (125 * a.rate)]
    lines += ['botat %d matchstart' % start, 'botat %d quit' % (start + int(a.minutes * 60000))]
    return text.rstrip('\n') + '\n' + '\n'.join(lines) + '\n'


def launch(a, run, i):
    world = run / ('m%d' % (i + 1))
    base = world / 'base'
    for sub in ('scripts', 'botfiles'):
        shutil.copytree(SRV / 'files' / sub, base / sub)
    shutil.copytree(SRV / 'seed', base / 'bot2-graph')
    shutil.copy2(a.dll, base / 'jampgamex86_64.dll')
    (base / 'play_bots.cfg').write_text(config(a, i, secrets.token_hex(12)))
    exe = GD / 'bin64' / 'xenjkded.x86_64.exe'
    args = [str(exe)]
    for k, v in (('fs_basepath', GD), ('fs_homepath', world), ('fs_game', 'base'), ('dedicated', 1), ('net_ip', '127.0.0.1'),
                 ('net_port', a.port + i), ('logfile', 1)):
        args += ['+set', k, str(v)]
    return subprocess.Popen(args + ['+exec', 'play_bots.cfg'], cwd=str(exe.parent), stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))


def play(a, run):
    import psutil
    servers = [(launch(a, run, i), time.monotonic()) for i in range(a.matches)]
    info = [dict(exit=None) for _ in servers]
    limit = 120 + a.minutes * 60 * 1.5
    try:
        while any(p.poll() is None for p, _ in servers):
            for (p, t0), d in zip(servers, info):
                if p.poll() is not None:
                    continue
                try:
                    c = psutil.Process(p.pid).cpu_times()
                    d.update(cpu_s=round(c.user + c.system, 1), wall_s=round(time.monotonic() - t0, 1))
                except psutil.Error:
                    pass
                if time.monotonic() - t0 > limit:
                    d['timeout'] = True
                    p.kill()
            time.sleep(1)
    finally:
        for p, _ in servers:
            if p.poll() is None:
                p.kill()
            p.wait()
    for (p, _), d in zip(servers, info):
        d['exit'] = p.returncode
    return info


def spells(on, rows_t, gap=0):
    """[(first index, last index)] of the stretches where on[i], joined over gaps up to `gap` ms."""
    out, s, e = [], None, None
    for i, v in enumerate(on):
        if v:
            if s is None:
                s = i
            elif rows_t[i] - rows_t[e] > gap + 40:
                out.append((s, e))
                s = i
            e = i
        elif s is not None and rows_t[i] - rows_t[e] > gap:
            out.append((s, e))
            s = None
    if s is not None:
        out.append((s, e))
    return out


def number(v):
    try:
        return float(v)
    except ValueError:
        return 0.0


def study(job):
    """One match: ({metric: value per 20 minutes}, facts, [(weight, line)])"""
    world, i, start = job
    log, ticks = files(world)
    hurt, kills, caps, errors, stand = [], 0, Counter(), [], dict(STAND)
    bumps = defaultdict(list)   # client -> times it touched another player in the air
    with opened(log) as f:
        for line in f:
            if '[HURT]' in line:
                m = re.search(r'level=(\d+) client=(\d+) by=(-?\d+) mod=MOD_(\S+) raw=(\d+) take=(\d+) armor=(\d+)', line)
                if m:
                    hurt.append((int(m[1]), m[2], m[3], m[4], int(m[5]), int(m[6]) + int(m[7])))
            elif 'edge=knock reason=contact' in line:
                m = re.search(r'client=(\d+) level=(\d+)', line)
                bumps[m[1]].append(int(m[2]))
            elif '[GRAPH] seed class=team_CTF_' in line and 'flag x=' in line:
                m = re.search(r'team_CTF_(red|blue)flag x=(\S+) y=(\S+)', line)
                stand['1' if m[1] == 'red' else '2'] = float(m[2]), float(m[3])
            elif ' Kill: ' in line:
                m = re.search(r'Kill: (\d+) (\d+) ', line)
                kills += bool(m and int(m[1]) < 8 and m[1] != m[2])
            elif '[' not in line[20:22] and ERRORS.search(line):
                errors.append(line.strip()[20:160])
    want = ('t client role job x y z speed hp goal_x goal_y goal_z target target_dist near near_dist shot shot_why seen weapon ground f r '
            'plan stage why over knock own_flag enemy_flag flag team').split()
    text = ('client role job target near shot shot_why seen weapon ground plan stage why over knock own_flag enemy_flag flag team').split()
    R = defaultdict(lambda: {k: [] for k in want})
    with opened(ticks) as f:
        rd = csv.reader(f)
        at = {k: n for n, k in enumerate(next(rd))}
        cols = [(k, at[k], k in text) for k in want]
        for row in rd:
            if len(row) != len(at):
                continue   # the last line of a stopped server
            q = R[row[at['client']]]
            for k, n, s in cols:
                q[k].append(row[n] if s else number(row[n]))
    end = max((q['t'][-1] for q in R.values()), default=start)
    minutes = max(.1, (end - start) / 60000)
    M, L = Counter(), []
    place = lambda q, n: '%d %d %d' % (q['x'][n], q['y'][n], q['z'][n])

    def add(weight, kind, q, c, n, words):
        L.append((weight, kind, 'm%d %5s  %-6s %-7s %s' % (i + 1, clock(int(q['t'][n]), start), NAMES[int(c)], q['role'][n], words)))

    row_at = {c: {int(t) // 24: n for n, t in enumerate(q['t'])} for c, q in R.items()}
    by = defaultdict(list)
    for t, v, b, mod, raw, dmg in hurt:
        by[v, b].append(t)
        if v == b and mod != 'FALLING':
            M['self_damage'] += dmg
        if mod == 'FALLING' and raw > 500 and v in R:
            q = R[v]
            n = next((row_at[v][k] for k in range(t // 24, t // 24 - 40, -1) if k in row_at[v]), None)
            if n is None:
                continue
            while n > 0 and q['ground'][n] == '-1' and t - q['t'][n] < 6000:
                n -= 1
            knocked = b not in (v, '-1') or any(q['knock'][k] not in ('0', '-', '') or q['plan'][k] == 'knock' for k in range(max(0, n - 12), min(len(q['t']), n + 8)))
            knocked = knocked or any(q['t'][n] - 300 <= b_t <= t for b_t in bumps[v])
            M['falls_knocked' if knocked else 'falls_own'] += 1
            if not knocked:
                add(60, 'fall', q, v, n, 'fell by its own move: %s, %s %s, speed %d, at %s' % (q['job'][n], q['plan'][n], q['stage'][n], q['speed'][n], place(q, n)))
    for c, q in R.items():
        T, N = q['t'], len(q['t'])
        alive = [q['hp'][n] > 0 and q['job'][n] not in ('dead', 'idle', '-') and T[n] >= start for n in range(N)]
        for s, e in spells([alive[n] and q['speed'][n] < 30 for n in range(N)], T):
            d = (T[e] - T[s]) / 1000
            if d <= 1.2:
                continue
            m = (s + e) // 2
            blocked = sum(q['stage'][k] in ('corridor', 'no_path') for k in range(s, e + 1)) > (e - s) / 2
            M['blocked_s' if blocked else 'still_s'] += d
            add(d * (12 if blocked or q['flag'][m] == '1' else 6), 'still', q, c, s, 'stood %.1f s: %s%s, hp %d, gun %s, shot "%s", nearest enemy or mate %d away, at %s, goal %d %d%s' % (
                d, q['job'][m], ' with the flag' if q['flag'][m] == '1' else '', q['hp'][m], q['weapon'][m], ' '.join(x for x in (q['shot'][m], q['shot_why'][m]) if x not in ('-', '')),
                q['near_dist'][m], place(q, m), q['goal_x'][m], q['goal_y'][m], ', path refused (%s)' % q['stage'][m] if blocked else ''))
        # keys pressed on the ground within 12 units for 1.2 s, and captures
        s = None
        # a capture: on the carrier's own stand the flag goes straight home (the log's end=captured also counts a fall in the pit)
        for n in range(1, N):
            if q['flag'][n - 1] == '1' and q['flag'][n] != '1' and q['enemy_flag'][n] == '0' and math.dist(stand[q['team'][n]], (q['x'][n], q['y'][n])) < 200:
                caps['red' if q['team'][n] == '1' else 'blue'] += 1
        for n in range(N + 1):
            push = n < N and alive[n] and q['ground'][n] != '-1' and abs(q['f'][n]) + abs(q['r'][n]) > 60
            if s is not None and (not push or math.dist((q['x'][s], q['y'][s], q['z'][s]), (q['x'][n], q['y'][n], q['z'][n])) >= 12):
                d = (T[n - 1] - T[s]) / 1000
                if d >= 1.2:
                    M['pushing_s'] += d
                    add(d * 12, 'pushing', q, c, s, 'pressed keys %.1f s going nowhere: %s, at %s' % (d, q['job'][s], place(q, s)))
                s = None
            if push and s is None:
                s = n
        held = [alive[n] and q['role'][n] != 'runner' and q['weapon'][n] == '10' and q['seen'][n] == '1' and
                q['shot'][n] in ('gate', 'moving', 'engage') and 300 < q['target_dist'][n] < 800 for n in range(N)]
        for s, e in spells(held, T, 400):
            if T[e] - T[s] >= 1500:
                M['golan_held_s'] += (T[e] - T[s]) / 1000
        wait = [alive[n] and 'rearm' in q['job'][n] and math.hypot(q['x'][n] - q['goal_x'][n], q['y'][n] - q['goal_y'][n]) < 40 for n in range(N)]
        for s, e in spells(wait, T, 200):
            if T[e] - T[s] > 1000:
                M['item_wait_s'] += (T[e] - T[s]) / 1000
        if q['role'][0] != 'runner':
            on = []
            for n in range(N):
                o = q['near'][n]
                k = row_at.get(o, {}).get(int(T[n]) // 24)
                on.append(bool(alive[n] and k is not None and q['near_dist'][n] < 200 and R[o]['team'][k] != q['team'][n] and
                               abs(R[o]['z'][k] - q['z'][n]) < 60 and q['target'][n] not in (o, '-1', '') and q['target_dist'][n] > 400))
            for s, e in spells(on, T, 200):
                if T[e] - T[s] > 300:
                    o = q['near'][s]
                    if not any(0 <= x - T[s] <= 1500 for x in by[o, c]):
                        M['close_ignored'] += 1
                        if T[e] - T[s] > 1500:
                            add((T[e] - T[s]) / 150, 'ignored', q, c, s, '%s close by for %.1f s and not hurt; target %s %d away' % (
                                NAMES[int(o)], (T[e] - T[s]) / 1000, NAMES[int(q['target'][s])], q['target_dist'][s]))
    for c in ('1', '5'):
        q = R.get(c)
        if q:
            for s, e in spells([v == '2' and t >= start for v, t in zip(q['own_flag'], q['t'])], q['t']):
                d = (q['t'][e] - q['t'][s]) / 1000
                if d > 4:
                    M['flag_down_s'] += d
                    add(d * 4, 'flag', q, c, s, 'their flag lay dropped %.0f s' % d)
    M['captures'], M['kills'] = sum(caps.values()), kills
    k = 20 / minutes
    return {m: round(M[m] * k, 1) for m, _, _ in METRICS}, dict(minutes=round(minutes, 1), red=caps['red'], blue=caps['blue'], errors=errors[:5],
                                                              short=False), L


def pack(world):
    for f in files(world):
        if f and f.exists():
            with open(f, 'rb') as src, gzip.open(str(f) + '.gz', 'wb', compresslevel=4) as dst:
                shutil.copyfileobj(src, dst, 1 << 20)
            f.unlink()


def mean(v):
    return sum(v) / len(v)


def report(run, against=None):
    meta = json.loads((run / 'run.json').read_text())
    jobs = [(str(run / ('m%d' % (i + 1))), i, START + i * STEP) for i in range(meta['matches'])]
    with ProcessPoolExecutor(min(4, len(jobs))) as pool:
        got = list(pool.map(study, jobs))
    out, bad = [], []
    for i, ((_, fact, _), info) in enumerate(zip(got, meta['info'])):
        fact['short'] = fact['minutes'] < meta['minutes'] - .2
        if info.get('exit') or info.get('timeout') or fact['short'] or fact['errors']:
            bad.append('m%d: exit %s, %.1f of %g minutes%s %s' % (i + 1, info.get('exit'), fact['minutes'], meta['minutes'],
                       ', stopped: too slow' if info.get('timeout') else '', '; '.join(fact['errors'])))
    M = {m: [g[0][m] for g in got] for m, _, _ in METRICS}
    out.append('%s: %d matches of %g minutes, %s' % (run.name, meta['matches'], meta['minutes'], meta['dll']))
    if meta['set']:
        out.append('settings: ' + ' '.join(meta['set']))
    if meta['info'] and meta['info'][0].get('wall_s'):
        out.append('played %.0f game minutes in %.1f minutes' % (sum(g[1]['minutes'] for g in got), max(x['wall_s'] for x in meta['info']) / 60))
    out.append('score, red to blue: ' + ', '.join('%d-%d' % (g[1]['red'], g[1]['blue']) for g in got))
    out += ['', 'BROKEN:'] + bad if bad else ['no crash, no error, all played to the end']
    old = None
    if against:
        old = json.loads((OUT / against / 'summary.json').read_text())['metrics']
        out += ['', 'per 20 minutes, mean and each match%s' % (' | before: ' + against)]
    else:
        out += ['', 'per 20 minutes, mean and each match']
    for m, words, way in METRICS:
        v = M[m]
        line = '%-52s %7.1f  (%s)' % (words, mean(v), ' '.join('%g' % x for x in v))
        if old and m in old:
            b = old[m]
            line = '%-88s | %7.1f  (%s)' % (line, mean(b), ' '.join('%g' % x for x in b))
            if way and len(v) > 1 and len(b) > 1:   # only when no match of one run overlaps the other
                if max(v) < min(b) or min(v) > max(b):
                    line += '  ' + ('BETTER' if (mean(v) < mean(b)) == (way < 0) else 'WORSE')
        out.append(line)
    if old:
        out.append('BETTER and WORSE: every match of one run is past every match of the other. Anything else can be chance.')
    kinds = defaultdict(list)
    for g in got:
        for w, kind, line in g[2]:
            kinds[kind].append((w, line))
    out += ['', 'moments to look at (python tools/bot_match.py --moment %s MATCH CLOCK)' % run.name]
    for kind in ('still', 'pushing', 'fall', 'ignored', 'flag'):
        for w, line in sorted(kinds[kind], reverse=True)[:8]:
            out.append(line)
    (run / 'summary.json').write_text(json.dumps(dict(metrics=M, facts=[g[1] for g in got]), indent=1))
    (run / 'report.txt').write_text('\n'.join(out) + '\n', encoding='utf-8')
    print('\n'.join(out))
    return bool(bad)


def moment(name, match, at, seconds):
    i = int(match.lstrip('m')) - 1
    m, s = at.split(':')
    t = START + i * STEP + (int(m) * 60 + int(s)) * 1000
    _, ticks = files(OUT / name / ('m%d' % (i + 1)))
    last = {}
    with opened(ticks) as f:
        for r in csv.DictReader(f):
            k = int(r['t'])
            if k > t + seconds * 1000:
                break
            if k < t - seconds * 1000 or k - last.get(r['client'], 0) < 500:
                continue
            last[r['client']] = k
            print('%5s.%d %-6s %-7s %-13s hp %-3s gun %-2s shot %-15s target %-6s %5.0f  at %5.0f %5.0f %5.0f speed %4.0f keys %s,%s goal %s %s %s %s%s' % (
                clock(k, START + i * STEP), (k - START - i * STEP) // 100 % 10, NAMES[int(r['client'])], r['role'], r['job'], r['hp'], r['weapon'], (r['shot'] + ' ' + r['shot_why']).strip(' -'),
                NAMES[int(r['target'])] if r['target'].isdigit() and int(r['target']) < 8 else '-', number(r['target_dist']), number(r['x']), number(r['y']), number(r['z']),
                number(r['speed']), r['f'], r['r'], r['goal_x'], r['goal_y'], r['plan'], r['stage'], ' FLAG' if r['flag'] == '1' else ''))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--name'); ap.add_argument('--matches', type=int, default=4, choices=(1, 2, 3, 4)); ap.add_argument('--minutes', type=float, default=20)
    ap.add_argument('--dll', type=Path, default=SRV / 'files' / 'game' / 'jampgamex86_64.dll')
    ap.add_argument('--cfg', type=Path, default=SRV / 'kejim.cfg', help='another settings file in place of the installed one')
    ap.add_argument('--set', action='append', default=[], metavar='NAME=VALUE'); ap.add_argument('--against', metavar='NAME')
    ap.add_argument('--rate', type=int, default=8, choices=(1, 2, 4, 8), help='game seconds a second at most')
    ap.add_argument('--map', action='append', default=[], help='another map, as mp/ctf_talay; more than one: match 1 on the first, and so on')
    ap.add_argument('--port', type=int, default=30800); ap.add_argument('--raw', action='store_true', help='leave the logs uncompressed')
    ap.add_argument('--report', metavar='NAME'); ap.add_argument('--moment', nargs=3, metavar=('NAME', 'MATCH', 'CLOCK')); ap.add_argument('--seconds', type=int, default=4)
    a = ap.parse_args()
    if a.moment:
        return moment(*a.moment, a.seconds)
    if a.report:
        return report(OUT / a.report, a.against)
    if a.against and not (OUT / a.against / 'summary.json').exists():
        raise SystemExit('no finished run called ' + a.against)
    require_free('C:/', OUT.anchor)   # both drives (AGENTS.md)
    run = OUT / (a.name or time.strftime('%Y%m%d-%H%M%S'))
    run.mkdir(parents=True)
    a.dll = a.dll.resolve()
    info = play(a, run)
    (run / 'run.json').write_text(json.dumps(dict(matches=a.matches, minutes=a.minutes, map=a.map, dll=str(a.dll), set=a.set, rate=a.rate, info=info), indent=1))
    bad = report(run, a.against)
    if not a.raw:
        with ProcessPoolExecutor(a.matches) as pool:
            list(pool.map(pack, [str(run / ('m%d' % (i + 1))) for i in range(a.matches)]))
        for i in range(a.matches):
            (run / ('m%d' % (i + 1)) / 'base' / 'jampgamex86_64.dll').unlink(missing_ok=True)
    print('\n' + str(run / 'report.txt'))
    return bad


if __name__ == '__main__':
    sys.exit(main())
