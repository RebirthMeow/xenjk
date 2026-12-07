#!/usr/bin/env python3
"""Real hit-order cases in recorded human games (sv_g2HitOrder, faults CMB-004 / CMB-005).

A demo carries what the server decided, not how: the disruptor's beam event (EV_DISRUPTOR_MAIN_SHOT: the muzzle in
origin2, the reported end point in the origin), its hit event (EV_DISRUPTOR_HIT, weapon 1 when it hit a player), a
rocket's hit event (EV_MISSILE_HIT on the missile, the player it hit in otherEntityNum) and every player's origin,
velocity and dead flag in the same snapshot. So one signature can be read straight from a demo: a hit on a player whose
reported end point lies well off that player's box. That is stock's end-point fault (the record's "end point more than
16 u off the victim"). A demo cannot say what the fix would have done, or which body part the server chose.

Positions in a demo are the snapshot's, taken after the server frame. A disruptor shot is traced while the shooter's
command runs, so a moving victim can be up to a frame (and a server's lag compensation, which the demo does not show)
away from where the trace met it. Only victims that stood still are counted as examples: speed under 30 u/s in the
snapshot and less than 8 u of movement over the 500 ms before.

    DM26_DIR=<folder with dm26.py> python tools/hit_order_demos.py --demos <list.txt or extract dirs> --out <dir>

--demos takes text files of demo paths (one per line) or folders of earlier study extracts (*.json.gz with a "demo"
field). Output: shots.csv (every disruptor and rocket hit on a player), report.txt. Demo paths and player names stay
out of the output; a demo is named by a hash of its path.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor, as_completed
import collections
import csv
import gzip
import hashlib
import json
import math
import os
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
MINS, MAXS, MAXS_CROUCH = (-15.0, -15.0, -24.0), (15.0, 15.0, 40.0), (15.0, 15.0, 16.0)
ROCKET_SIZE = 3.0
STILL_SPEED, STILL_MOVE, STILL_MS = 30.0, 8.0, 500
EF_DEAD = 1 << 1
EV_BITS = 0x300


def enum_index(header, first, names):
    s = (ROOT / header).read_text(encoding='latin1')
    i = s.index('	' + first)
    body = s[i:re.compile(r'}\s*\w+_t\s*;').search(s, i).start()]
    found = re.findall(r'^\s*(%s\w*)' % first.split('_')[0], body, re.M)
    return {n: found.index(n) for n in names}


EV = enum_index('codemp/game/bg_public.h', 'EV_NONE', ['EV_DISRUPTOR_MAIN_SHOT', 'EV_DISRUPTOR_SNIPER_SHOT',
                                                       'EV_DISRUPTOR_HIT', 'EV_MISSILE_HIT', 'EV_MISSILE_MISS'])
EF_ALT_FIRING = 1 << 10
ET = enum_index('codemp/game/bg_public.h', 'ET_GENERAL', ['ET_PLAYER', 'ET_MISSILE', 'ET_EVENTS'])
WP = enum_index('codemp/game/bg_weapons.h', 'WP_NONE', ['WP_DISRUPTOR', 'WP_ROCKET_LAUNCHER'])


def box_of(origin, crouch=False):
    hi = MAXS_CROUCH if crouch else MAXS
    return [origin[i] + MINS[i] for i in range(3)], [origin[i] + hi[i] for i in range(3)]


def point_box(p, lo, hi, grow=0.0):
    return math.sqrt(sum(max(lo[i] - grow - p[i], 0.0, p[i] - hi[i] - grow) ** 2 for i in range(3)))


def ray_box(o, d, lo, hi, grow=0.0):
    """(entry, exit) distances of the ray o + t d (d a unit vector, t >= 0) through the box, or None."""
    t0, t1 = 0.0, 1e9
    for i in range(3):
        a, b = lo[i] - grow, hi[i] + grow
        if abs(d[i]) < 1e-9:
            if o[i] < a or o[i] > b:
                return None
            continue
        u, v = (a - o[i]) / d[i], (b - o[i]) / d[i]
        if u > v:
            u, v = v, u
        t0, t1 = max(t0, u), min(t1, v)
        if t0 > t1:
            return None
    return t0, t1


def demo_id(path):
    return hashlib.sha1(str(path).encode('utf-8')).hexdigest()[:12]


def scan(path):
    sys.path.insert(0, os.environ['DM26_DIR'])
    import dm26
    E = dm26.ENT_IDX
    bx, by, bz = E['pos.trBase[0]'], E['pos.trBase[1]'], E['pos.trBase[2]']
    vx, vy, vz = E['pos.trDelta[0]'], E['pos.trDelta[1]'], E['pos.trDelta[2]']
    o2 = E['origin2[0]'], E['origin2[1]'], E['origin2[2]']
    et, evf, evp, eff, wpn, oth, legs = (E['eType'], E['event'], E['eventParm'], E['eFlags'], E['weapon'],
                                         E['otherEntityNum'], E['legsAnim'])
    out = dict(demo=demo_id(path), rows=[], snaps=0, error='', serverinfo={})
    hist = collections.defaultdict(list)     # client -> [(t, origin)]
    seen = {}                                 # event key -> time first seen
    last_missile_ev = {}
    parser = dm26.DemoParser()
    prev_t = None
    try:
        for ev in parser.parse_file(str(path)):
            if ev[0] == 'gamestate':
                info = dm26.parse_info_string(str(parser.configstrings.get(0, '')).strip().strip('"'))
                out['serverinfo'] = {k: info.get(k) for k in ('sv_fps', 'g_unlagged', 'mapname', 'gamename', 'sv_maxRate')
                                     if k in info}
                hist.clear()
                continue
            if ev[0] != 'snapshot':
                continue
            snap = ev[1]
            t, ps = snap.serverTime, snap.ps
            out['snaps'] += 1
            dt = t - prev_t if prev_t is not None and 0 < t - prev_t < 1000 else 50
            prev_t = t
            players, events = {}, []
            for num, st in snap.entities:
                typ = st[et]
                if num < 32 and typ == ET['ET_PLAYER']:
                    players[num] = st
                elif typ >= ET['ET_EVENTS']:
                    events.append((num, st, typ - ET['ET_EVENTS']))
                elif st[evf] and (st[evf] & ~EV_BITS) == EV['EV_MISSILE_HIT']:
                    # G_MissileImpact turns the missile into ET_GENERAL as it explodes
                    if last_missile_ev.get(num) != (st[evf], st[bx], st[by]):
                        last_missile_ev[num] = (st[evf], st[bx], st[by])
                        events.append((num, st, EV['EV_MISSILE_HIT']))
            # the POV is not in the entity list: its playerstate
            me = ps['clientNum']
            pov = dict(origin=(ps['origin[0]'], ps['origin[1]'], ps['origin[2]']),
                       vel=(ps['velocity[0]'], ps['velocity[1]'], ps['velocity[2]']),
                       dead=ps['stats'][0] <= 0, crouch=bool(ps['pm_flags'] & 1) if 'pm_flags' in ps else False)
            bodies = {me: pov}
            for n, st in players.items():
                bodies[n] = dict(origin=(st[bx], st[by], st[bz]), vel=(st[vx], st[vy], st[vz]),
                                 dead=bool(st[eff] & EF_DEAD), crouch=False, legs=st[legs] & ~0x800)
            for n, b in bodies.items():
                h = hist[n]
                h.append((t, b['origin']))
                while h and t - h[0][0] > 1500:
                    h.pop(0)

            def still(n):
                b = bodies[n]
                if math.hypot(*b['vel']) >= STILL_SPEED:
                    return False
                h = [o for tt, o in hist[n] if t - tt <= STILL_MS]
                if len(h) < 2 or t - min(tt for tt, _ in hist[n] if t - tt <= STILL_MS) < STILL_MS * 0.8:
                    return False
                return max(math.dist(o, b['origin']) for o in h) < STILL_MOVE

            shots, snipes, alt_marks = {}, {}, set()
            for num, st, e in events:
                p = (st[bx], st[by], st[bz])
                key = (num, e, round(p[0]), round(p[1]), round(p[2]))
                if key in seen and t - seen[key] < 400:
                    continue
                seen[key] = t
                k = (round(p[0]), round(p[1]), round(p[2]))
                if e == EV['EV_DISRUPTOR_MAIN_SHOT']:
                    shots[k] = (st[o2[0]], st[o2[1]], st[o2[2]], st[evp])
                elif e == EV['EV_DISRUPTOR_SNIPER_SHOT']:
                    snipes[k] = (st[o2[0]], st[o2[1]], st[o2[2]], st[evp], st[oth])
                elif e == EV['EV_MISSILE_MISS'] and st[eff] & EF_ALT_FIRING:
                    # WP_DisruptorAltFire marks a hit on a player with an alt-firing impact at the end point
                    alt_marks.add(k)
            for k, (mx, my, mz, shooter, victim) in snipes.items():
                if k in alt_marks and victim < 32 and victim in bodies and victim != shooter:
                    rows_for(out, t, 'disruptor_alt', shooter, (mx, my, mz), k, victim, bodies, still, dt=dt)
            for num, st, e in events:
                p = (st[bx], st[by], st[bz])
                if e == EV['EV_DISRUPTOR_HIT'] and st[wpn] == 1:
                    k = (round(p[0]), round(p[1]), round(p[2]))
                    if seen.get((num, e) + k) != t or k not in shots:
                        continue
                    mx, my, mz, shooter = shots[k]
                    muzzle = (mx, my, mz)
                    rows_for(out, t, 'disruptor', shooter, muzzle, p, None, bodies, still, dt=dt)
                elif e == EV['EV_MISSILE_HIT'] and st[wpn] == WP['WP_ROCKET_LAUNCHER'] and st[oth] < 32:
                    vel = (st[vx], st[vy], st[vz])
                    rows_for(out, t, 'rocket', None, None, p, st[oth], bodies, still, dt=dt)
    except Exception as exc:
        out['error'] = '%s: %s' % (type(exc).__name__, exc)
    return out


def rows_for(out, t, weapon, shooter, muzzle, p, victim, bodies, still, dt=50):
    """One row per hit on a player: which body the shot most plausibly hit and how far the reported end point is
    from that body's box."""
    if weapon.startswith('disruptor'):
        d = [p[i] - muzzle[i] for i in range(3)]
        L = math.sqrt(sum(x * x for x in d))
        if L < 1:
            return
        d = [x / L for x in d]
        best = None
        for n, b in bodies.items():
            if n == shooter or (b['dead'] and n != victim) or (victim is not None and n != victim):
                continue
            lo, hi = box_of(b['origin'], b['crouch'])
            hit = ray_box(muzzle, d, lo, hi)
            if not hit and victim is not None:
                hit = (L, L)    # the named victim's box is off the ray altogether: measure from the end point
            if not hit:
                continue
            gap = max(hit[0] - L, L - hit[1], 0.0)     # along the shot, from the end point to the box
            if best is None or gap < best[0]:
                best = (gap, n, hit)
        if best is None:
            return
        gap, victim, hit = best
        off = point_box(p, *box_of(bodies[victim]['origin'], bodies[victim]['crouch']))
        # corpses the line passes before the end point or the victim's box
        corpses = [n for n, b in bodies.items() if b['dead'] and n != shooter and ray_box(muzzle, d, *box_of(b['origin']))
                   and ray_box(muzzle, d, *box_of(b['origin']))[0] < max(L, hit[1])]
        others = [n for n, b in bodies.items() if n not in (shooter, victim) and not b['dead']
                  and ray_box(muzzle, d, *box_of(b['origin']))]
        side = 'short' if L < hit[0] else 'past' if L > hit[1] else 'in'
    else:
        if victim not in bodies:
            return
        off = point_box(p, *box_of(bodies[victim]['origin'], bodies[victim]['crouch']), grow=ROCKET_SIZE)
        gap, side, corpses, others, L = off, '', [], [], 0.0
    b = bodies[victim]
    out['rows'].append(dict(demo=out['demo'], t=t, weapon=weapon, victim=victim, shooter=-1 if shooter is None else shooter,
                            still=int(still(victim)), speed=round(math.hypot(*b['vel'])), off=round(off, 1),
                            # how far the victim can have moved between the trace and this snapshot: one snapshot
                            # interval plus one server frame (sv_fps 30)
                            allow=round(math.hypot(*b['vel']) * (dt + 34) / 1000.0 + 2.0, 1), dt=dt,
                            gap=round(gap, 1), side=side, range=round(L), corpses=len(corpses), others=len(others),
                            end='%.0f,%.0f,%.0f' % tuple(p), victim_origin='%.0f,%.0f,%.0f' % tuple(b['origin']),
                            muzzle='' if muzzle is None else '%.0f,%.0f,%.0f' % tuple(muzzle),
                            legs=b.get('legs', -1)))


def demo_list(specs):
    paths = []
    for spec in specs:
        sp = Path(spec)
        if sp.is_dir():
            for f in sorted(sp.glob('*.json.gz')):
                try:
                    paths.append(json.load(gzip.open(f))['demo'])
                except Exception:
                    pass
        else:
            paths += [ln.strip() for ln in sp.read_text(encoding='utf-8').splitlines() if ln.strip()]
    return sorted(set(p for p in paths if Path(p).exists()))


def report(rows, demos, errors, infos):
    out = []
    say = out.append
    say('%d demos scanned (%d with a parse error); server settings seen: %s' % (demos, errors, dict(infos)))
    for w in ('disruptor', 'disruptor_alt', 'rocket'):
        rs = [r for r in rows if r['weapon'] == w]
        st = [r for r in rs if r['still']]
        say('')
        say('%s: %d hits on a player; %d on a victim that stood still' % (w, len(rs), len(st)))
        for cut in (16, 32, 64):
            say('  end point more than %d u off the victim\'s box: %d of all, %d of still victims, %d beyond the '
                'victim\'s possible movement as well' % (
                cut, sum(r['off'] > cut for r in rs), sum(r['off'] > cut for r in st),
                sum(r['off'] > cut + r['allow'] for r in rs)))
        if w.startswith('disruptor'):
            say('  a corpse on the line before the hit: %d (still victim %d)' % (
                sum(r['corpses'] > 0 for r in rs), sum(r['corpses'] > 0 for r in st)))
            say('  another living player on the line: %d' % sum(r['others'] > 0 for r in rs))
            say('  still victims more than 16 u off, by side: %s' % dict(collections.Counter(
                r['side'] for r in st if r['off'] > 16)))
    say('')
    fmt = ('  %(weapon)s demo %(demo)s t=%(t)d victim %(victim)d off %(off).1f u allow %(allow).1f (%(side)s) '
           'range %(range)d speed %(speed)d still %(still)d corpses %(corpses)d end %(end)s victim at %(victim_origin)s '
           'muzzle %(muzzle)s')
    say('Largest offsets on still victims:')
    for r in sorted((r for r in rows if r['still']), key=lambda r: -r['off'])[:10]:
        say(fmt % r)
    say('')
    say('Largest offsets beyond the victim\'s possible movement (off minus allowance):')
    for r in sorted(rows, key=lambda r: -(r['off'] - r['allow']))[:15]:
        say(fmt % r)
    return '\n'.join(out) + '\n'


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--demos', nargs='+', required=True)
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--jobs', type=int, default=4)
    ap.add_argument('--limit', type=int, default=0)
    args = ap.parse_args()
    if not os.environ.get('DM26_DIR'):
        sys.exit('set DM26_DIR to the folder with the dm26 demo parser (dm26.py)')
    paths = demo_list(args.demos)
    if args.limit:
        paths = paths[:args.limit]
    args.out.mkdir(parents=True, exist_ok=True)
    rows, errors, infos = [], 0, collections.Counter()
    with ProcessPoolExecutor(args.jobs) as ex:
        futs = [ex.submit(scan, p) for p in paths]
        for i, f in enumerate(as_completed(futs)):
            r = f.result()
            rows += r['rows']
            errors += bool(r['error'])
            infos[json.dumps(r['serverinfo'], sort_keys=True)] += 1
            print('%d/%d %s rows=%d snaps=%d %s' % (i + 1, len(paths), r['demo'], len(r['rows']), r['snaps'], r['error']),
                  flush=True)
    if rows:
        with (args.out / 'shots.csv').open('w', newline='', encoding='utf-8') as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0]))
            w.writeheader()
            w.writerows(rows)
    text = report(rows, len(paths), errors, infos)
    (args.out / 'report.txt').write_text(text, encoding='utf-8')
    print(text)


if __name__ == '__main__':
    main()
