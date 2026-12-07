#!/usr/bin/env python3
"""Where the hit-order fault happens: real examples from tools/hit_order_lab.py, drawn to scale.

    python tools/stockfix_situations.py --situations <dir> --live <dir> --out <file.html>

--situations is a hit_order_lab.py output folder of the fixture run (corpse, touch, corner and the rest);
--live is one of a --live run (a bot CTF match sampled as played). Every shape and point drawn comes from the logs:
boxes from HITORDER_SCENE / HITORDER_LIVE_BODY, shots and hits from HITORDER_EXAMPLE / HITORDER_LIVE_EXAMPLE.
Bodies are drawn as their bounding boxes; the mesh inside is not drawn.
"""
import argparse
import html
import math
import re
from pathlib import Path

STOCK, FIXED = 'var(--s2)', 'var(--s1)'   # orange stock, blue fix, as the in-game pictures draw them


def esc(s):
    return html.escape(str(s), quote=True)


def vec(s):
    return [float(x) for x in s.split(',')]


def hit(s):
    """'client1@x,y,z,f0.5' (fixtures) or '1@x,y,z' (live) -> (name, point)."""
    name, rest = s.split('@')
    p = rest.split(',')
    name = name if not name.lstrip('-').isdigit() else ('world' if int(name) == 1022 else
                                                         'none' if int(name) == 1023 else 'client%s' % name)
    return name, [float(x) for x in p[:3]]


def label(name, bodies):
    for b in bodies:
        if name == 'client%d' % b['ent']:
            return b['label']
    return {'world': 'the wall', 'none': 'nothing'}.get(name, name)


def span(start, end, b):
    """Part of the shot inside box b (grown by size), as (enter, leave) distances, or None."""
    d = [end[i] - start[i] for i in range(3)]
    L = math.sqrt(sum(x * x for x in d))
    lo, hi = 0.0, 1.0
    for i in range(3):
        mn = b['origin'][i] + b['mins'][i]
        mx = b['origin'][i] + b['maxs'][i]
        if abs(d[i]) < 1e-9:
            if not mn <= start[i] <= mx:
                return None
            continue
        t0, t1 = (mn - start[i]) / d[i], (mx - start[i]) / d[i]
        lo, hi = max(lo, min(t0, t1)), min(hi, max(t0, t1))
    return (lo * L, hi * L) if lo <= hi else None


def draw(ex, title, note):
    start, end, bodies = ex['start'], ex['end'], ex['bodies']
    d = [end[i] - start[i] for i in range(3)]
    L = math.sqrt(sum(x * x for x in d))
    u = [x / L for x in d]
    along = lambda p: sum((p[i] - start[i]) * u[i] for i in range(3))
    h0, h1 = ex['h0'], ex['h1']
    W, H = 640, 250
    out = ['<h3>%s</h3><p class="note">%s</p>' % (esc(title), note)]

    # -- top-down, centred on the bodies
    cx = sum(b['origin'][0] for b in bodies) / len(bodies)
    cy = sum(b['origin'][1] for b in bodies) / len(bodies)
    half = 70.0
    sc = (H - 30) / (2 * half)
    X = lambda x: W / 4 + (x - cx) * sc
    Y = lambda y: (H - 30) / 2 + 10 - (y - cy) * sc
    s = ['<svg viewBox="0 0 %d %d" role="img" aria-label="%s, from above">' % (W, H, esc(title)),
         '<text x="4" y="12" class="tick">from above (%d units across)</text>' % (2 * half)]
    if ex.get('wall'):
        e, n, a = ex['wall']
        p0 = [e[0] - a[0] * 400, e[1] - a[1] * 400]
        s.append('<path d="M%g,%g L%g,%g L%g,%g L%g,%g z" class="wall"/>' % (
            X(e[0]), Y(e[1]), X(p0[0]), Y(p0[1]), X(p0[0] - n[0] * 40), Y(p0[1] - n[1] * 40),
            X(e[0] - n[0] * 40), Y(e[1] - n[1] * 40)))
    for b in bodies:
        o, mn, mx = b['origin'], b['mins'], b['maxs']
        s.append('<rect x="%g" y="%g" width="%g" height="%g" class="%s"><title>%s</title></rect>' % (
            X(o[0] + mn[0]), Y(o[1] + mx[1]), (mx[0] - mn[0]) * sc, (mx[1] - mn[1]) * sc,
            'corpse' if b['dead'] else 'box', esc(b['label'])))
        s.append('<text x="%g" y="%g" class="tick" text-anchor="middle">%s</text>' % (
            X(o[0]), Y(o[1]) + 4, esc(b['short'])))
    # the shot, clipped to the window
    t0 = max(0.0, along([cx, cy, start[2]]) - 1.6 * half)
    t1 = min(L, along([cx, cy, start[2]]) + 1.6 * half)
    a0 = [start[i] + u[i] * t0 for i in range(3)]
    a1 = [start[i] + u[i] * t1 for i in range(3)]
    s.append('<line x1="%g" y1="%g" x2="%g" y2="%g" class="shot"/>' % (
        X(a0[0]), Y(a0[1]), X(a1[0]), Y(a1[1])))
    for (name, p), col, who in ((h0, STOCK, 'stock'), (h1, FIXED, 'sv_g2HitOrder 1')):
        s.append('<circle cx="%g" cy="%g" r="5" fill="%s" class="dot"><title>%s: %s at %.1f,%.1f,%.1f</title></circle>' % (
            X(p[0]), Y(p[1]), col, who, esc(label(name, bodies)), p[0], p[1], p[2]))

    # -- along the shot: distance on x, height on y
    zs = [b['origin'][2] + b['mins'][2] for b in bodies] + [b['origin'][2] + b['maxs'][2] for b in bodies]
    z0, z1 = min(zs) - 8, max(zs) + 8
    spans = [(b, span(start, end, b)) for b in bodies]
    ds = [v for _, sp in spans if sp for v in sp] + [along(h0[1]), along(h1[1])]
    if ex.get('wall_d'):
        ds.append(ex['wall_d'])
    d0, d1 = min(ds) - 10, max(ds) + 10
    if d1 - d0 < 60:
        m = (d0 + d1) / 2
        d0, d1 = m - 30, m + 30
    left = W / 2 + 20
    PX = lambda v: left + (v - d0) / (d1 - d0) * (W - left - 10)
    PZ = lambda z: H - 40 - (z - z0) / (z1 - z0) * (H - 70)
    s.append('<text x="%g" y="12" class="tick">along the shot (distance from the shooter, height)</text>' % left)
    for b, sp in spans:
        if not sp:
            continue
        s.append('<rect x="%g" y="%g" width="%g" height="%g" class="%s"><title>%s: shot inside its box from %.1f to %.1f u'
                 '</title></rect>' % (PX(sp[0]), PZ(b['origin'][2] + b['maxs'][2]), max(1, PX(sp[1]) - PX(sp[0])),
                                      PZ(b['origin'][2] + b['mins'][2]) - PZ(b['origin'][2] + b['maxs'][2]),
                                      'corpse' if b['dead'] else 'box', esc(b['label']), sp[0], sp[1]))
        s.append('<text x="%g" y="%g" class="tick" text-anchor="middle">%s</text>' % (
            (PX(sp[0]) + PX(sp[1])) / 2, PZ(b['origin'][2] + b['maxs'][2]) - 4, esc(b['short'])))
    if ex.get('wall_d'):
        s.append('<line x1="%g" x2="%g" y1="%g" y2="%g" class="walledge"/>' % (
            PX(ex['wall_d']), PX(ex['wall_d']), PZ(z1), PZ(z0)))
        s.append('<text x="%g" y="%g" class="tick" text-anchor="middle">wall</text>' % (PX(ex['wall_d']), PZ(z0) + 12))
    zs_at = lambda t: start[2] + u[2] * t
    s.append('<line x1="%g" y1="%g" x2="%g" y2="%g" class="shot"/>' % (PX(d0), PZ(zs_at(d0)), PX(d1), PZ(zs_at(d1))))
    for (name, p), col, who, dy in ((h0, STOCK, 'stock', -10), (h1, FIXED, 'sv_g2HitOrder 1', 18)):
        t = along(p)
        s.append('<circle cx="%g" cy="%g" r="5" fill="%s" class="dot"><title>%s: %s, %.1f u from the shooter</title>'
                 '</circle>' % (PX(t), PZ(p[2]), col, who, esc(label(name, bodies)), t))
    step = next(v for v in (5, 10, 20, 50, 100, 200) if (d1 - d0) / v <= 8)
    for k in range(int(math.ceil(d0 / step)) * step, int(d1) + 1, step):
        s.append('<text x="%g" y="%g" class="tick" text-anchor="middle">%d</text>' % (PX(k), H - 22, k))
    s.append('<text x="%g" y="%g" class="tick" text-anchor="middle">units from the shooter</text>' % (
        (left + W) / 2, H - 6))
    s.append('</svg>')
    out.append(''.join(s))
    out.append('<div class="legend"><span><i style="background:%s"></i>stock hits %s at %.1f u</span>'
               '<span><i style="background:%s"></i>sv_g2HitOrder 1 hits %s at %.1f u</span></div>' % (
                   STOCK, esc(label(h0[0], bodies)), along(h0[1]), FIXED, esc(label(h1[0], bodies)), along(h1[1])))
    return '\n'.join(out)


def describe(e):
    """What happened in this shot, in words, from its own numbers."""
    start, end, bodies = e['start'], e['end'], e['bodies']
    L = math.dist(start, end)
    u = [(end[i] - start[i]) / L for i in range(3)]
    along = lambda p: sum((p[i] - start[i]) * u[i] for i in range(3))
    parts = []
    entries = sorted(((sp[0], b) for b in bodies for sp in [span(start, end, b)] if sp), key=lambda x: x[0])
    if len(entries) > 1:
        parts.append('The shot enters %s first (at %.1f u), then %s (at %.1f u).' % (
            entries[0][1]['label'], entries[0][0], entries[1][1]['label'], entries[1][0]))
    elif entries:
        parts.append("The shot enters %s's box at %.1f u." % (entries[0][1]['label'], entries[0][0]))
    if e.get('wall_d'):
        parts.append('It meets the wall at %.1f u.' % e['wall_d'])
    (n0, p0), (n1, p1) = e['h0'], e['h1']
    parts.append('Stock: %s, end point at %.1f u. With sv_g2HitOrder 1: %s, at %.1f u.' % (
        label(n0, bodies), along(p0), label(n1, bodies), along(p1)))
    return ' '.join(parts)


def body(ent, origin, mins, maxs, dead, lab, short):
    return dict(ent=ent, origin=origin, mins=mins, maxs=maxs, dead=dead, label=lab, short=short)


def fixtures(folder):
    """Examples from the fixture run, each with the bodies of its scene."""
    out = []
    for f in sorted(Path(folder).glob('*/console.log')):
        world = f.parent.name.replace('hitorder-', '')
        run, scenes, corner = 0, {}, None
        for l in f.read_text(errors='replace').splitlines():
            if 'HITORDER_' not in l:
                continue
            l = l[l.find('HITORDER_'):]
            kv = dict(re.findall(r'(\w+)=(\S+)', l))
            if l.startswith('HITORDER_BEGIN'):
                run += 1
                scenes, corner = {}, None
                a_from = vec(kv['from'])
            elif l.startswith('HITORDER_SCENE') and 'ent' in kv:
                scenes.setdefault(kv['fixture'], []).append(kv)
            elif l.startswith('HITORDER_CORNER') and 'edge' in kv:
                corner = kv
            elif l.startswith('HITORDER_EXAMPLE'):
                fx = kv['fixture']
                if fx == 'corner' and corner:
                    bl = [body(1, vec(corner['target']), [-15, -15, -24], [15, 15, 40], False, 'player A', 'A')]
                    n = vec(corner['wall_normal']) + [0]
                    a = vec(corner['along']) + [0]
                    wall = (vec(corner['edge']), n, a)
                elif fx in scenes:
                    bl = []
                    for k, sc in enumerate(scenes[fx]):
                        dead = sc['dead'] == '1'
                        name = 'corpse' if dead else ('client 0' if sc['ent'] == '0' else 'player %s' % 'AB'[k])
                        bl.append(body(int(sc['ent']), vec(sc['origin']), vec(sc['mins']), vec(sc['maxs']), dead,
                                       '%s (%s)' % (name, sc['pose']), 'corpse' if dead else name.replace('player ', '')))
                    wall = None
                else:
                    continue
                st, en = vec(kv['start']), vec(kv['end'])
                ex = dict(world=world, run=run, fixture=fx, weapon=kv['weapon'], start=st, end=en,
                          h0=hit(kv['g2HitOrder0']), h1=hit(kv['g2HitOrder1']), bodies=bl, wall=wall,
                          ref=kv['reference'])
                if wall:
                    # where the shot meets the wall's plane
                    e, nn, _ = wall
                    dn = sum((en[i] - st[i]) * nn[i] for i in range(2))
                    if abs(dn) > 1e-6:
                        t = sum((e[i] - st[i]) * nn[i] for i in range(2)) / dn
                        L = math.dist(st, en)
                        ex['wall_d'] = t * L if 0 < t < 1 else None
                out.append(ex)
    return out


def live(folder):
    out, rates = [], {}
    for f in sorted(Path(folder).glob('*/console.log')):
        cur = None
        for l in f.read_text(errors='replace').splitlines():
            if 'HITORDER_' not in l:
                continue
            l = l[l.find('HITORDER_'):]
            kv = dict(re.findall(r'(\w+)=(\S+)', l))
            if l.startswith('HITORDER_LIVE_EXAMPLE'):
                cur = dict(world=kv['map'], weapon=kv['weapon'], start=vec(kv['eye']), end=vec(kv['end']),
                           h0=hit(kv['g2HitOrder0']), h1=hit(kv['g2HitOrder1']), aim=int(kv['aim']),
                           shooter=int(kv['shooter']), exact=int(kv['exact'].split(',')[0]), bodies=[], wall=None)
                out.append(cur)
            elif l.startswith('HITORDER_LIVE_BODY') and cur is not None:
                ent, dead = int(kv['ent']), kv['dead'] == '1'
                mz = float(kv['maxs_z'])
                nm = 'corpse of client %d' % ent if dead else 'client %d%s' % (ent, ' (aimed at)' if ent == cur['aim'] else '')
                cur['bodies'].append(body(ent, vec(kv['origin']), [-15, -15, -24], [15, 15, mz], dead, nm,
                                          'corpse' if dead else str(ent)))
            elif l.startswith('HITORDER_LIVE '):
                t = rates.setdefault(kv['weapon'], {})
                for k, v in kv.items():
                    if v.isdigit():
                        t[k] = t.get(k, 0) + int(v)
                t['samples'] = t.get('samples', 0) + 1
    return out, rates


CSS = """
.viz-root{color-scheme:light;--bg:#fff;--ink:#191919;--ink2:#666;--grid:#e6e6e6;--s1:#257de0;--s2:#f47230;
 font:15px/1.45 system-ui,-apple-system,"Segoe UI",sans-serif;background:var(--bg);color:var(--ink);max-width:700px;margin:0 auto;padding:24px}
@media (prefers-color-scheme: dark){:root:where(:not([data-theme="light"])) .viz-root{color-scheme:dark;--bg:#191919;--ink:#efefef;--ink2:#9c9c9c;--grid:#333;--s1:#338ced;--s2:#e76624}}
:root[data-theme="dark"] .viz-root{color-scheme:dark;--bg:#191919;--ink:#efefef;--ink2:#9c9c9c;--grid:#333;--s1:#338ced;--s2:#e76624}
body{margin:0;background:var(--bg)} h1{font-size:22px} h2{font-size:19px;margin-top:36px} h3{font-size:16px;margin:26px 0 4px}
.note{color:var(--ink2);font-size:13px;margin:2px 0 8px} svg{width:100%;height:auto;display:block;border:1px solid var(--grid);border-radius:6px}
svg text{fill:var(--ink2);font-size:11px} .box{fill:none;stroke:var(--ink);stroke-width:1.5;stroke-dasharray:4 3}
.corpse{fill:var(--grid);stroke:var(--ink2);stroke-width:1.5} .wall{fill:var(--ink2);opacity:.45} .walledge{stroke:var(--ink2);stroke-width:4;opacity:.6}
.shot{stroke:var(--ink2);stroke-width:1.5} .dot{stroke:var(--bg);stroke-width:2}
.legend{display:flex;gap:16px;font-size:13px;color:var(--ink2);margin:4px 0 10px;flex-wrap:wrap} .legend i{display:inline-block;width:10px;height:10px;border-radius:5px;margin-right:6px}
table{border-collapse:collapse;font-size:13px} td,th{border-bottom:1px solid var(--grid);padding:3px 8px;text-align:right} th:first-child,td:first-child{text-align:left}
"""


SHOT_CASES = [
    ('endpoint', 'One player, stock\'s end point', 'A disruptor shot that hits the player. Stock puts the hit point '
     'where the radius test met a triangle\'s plane, here far from where the shot meets the body. The game draws the '
     'beam\'s end and the impact there; a rocket explodes there, and its splash is centred there. Here both settings '
     'name the same body part, so the damage is the same.'),
    ('touch', 'Two players side by side, a rocket', 'Boxes touching. Stock takes the body whose box the rocket\'s box '
     'entered first; the fix takes the body the rocket meets first.'),
    ('corner', 'A player at the end of a wall, a rocket', 'The fix stops where the rocket meets the world in front of '
     'the player; stock hits the player behind that point.'),
    ('damage', 'One player, a different body part', 'A disruptor shot whose centre line meets the head. Stock reads '
     'the body part from the triangle its radius test kept, which here is not the head, so the damage changes.'),
    ('corpse', 'Standing over a fresh corpse', 'The bot at the standing player\'s feet was killed for real and its '
     'body moved there; it keeps its hit mesh until it respawns. A corpse\'s limbs can lie outside its box, and the '
     'fix counts a point on the shot\'s centre line wherever it is.'),
]
VIEW_NAMES = {'side': 'from the side', 'eye': 'from behind the shooter', 'top': 'from above',
              'triangle': ('the triangle stock\'s radius test took, drawn from the server\'s numbers '
                           '(tools/hit_order_triangle.py): it never touches the shot, and its plane, stretched, '
                           'crosses the shot in front of the body')}
LOC_NAMES = {-1: 'none', 0: 'none', 1: 'right foot', 2: 'left foot', 3: 'right leg', 4: 'left leg', 5: 'waist',
             6: 'back (right)', 7: 'back (left)', 8: 'back', 9: 'chest (right)', 10: 'chest (left)', 11: 'chest',
             12: 'right arm', 13: 'left arm', 14: 'right hand', 15: 'left hand', 16: 'head'}


def shot_section(folder, out):
    """In-game pictures from tools/hit_order_shots.py, with each case's HITORDER_SHOW line as its caption."""
    import os
    lines, fails = {}, {}
    log = folder / 'shots.log'   # the HITORDER_SHOW lines of the client's log (the lab replies over rcon)
    for l in (log.read_text(errors='replace').splitlines() if log.exists() else []):
        if 'HITORDER_SHOW case=' in l:
            kv = dict(re.findall(r'(\w+)=(\S+)', l[l.find('HITORDER_'):]))
            lines[kv['case']] = kv
        elif 'HITORDER_SHOW_FAIL case=' in l:
            m = re.search(r'case=(\w+) (.*)', l)
            fails[m.group(1)] = m.group(2)
    parts = ['<h2>In the game</h2>',
             '<p class="note">Two bots on mp/ffa3, held still in their own animations, a dedicated server running the '
             'fixed engine, the installed client as a spectator. The bodies are what the client draws; the lines are '
             'the server\'s traces, drawn with test lines: white the shot, orange where stock hits, blue where '
             '<code>sv_g2HitOrder 1</code> hits (each a small cross with a pin above it), yellow the bodies\' boxes. '
             'The lab picked, for each case, the shot of a grid where the two differ most.</p>']
    for case, title, note in SHOT_CASES:
        imgs = [folder / ('ho_%s_%s.jpg' % (case, v)) for v in ('side', 'eye', 'top')]
        imgs.append(folder / ('ho_%s_triangle.png' % case))
        imgs = [p for p in imgs if p.exists()]
        if not imgs:
            if case in fails:
                parts.append('<h3>%s</h3><p class="note">%s No shot of the grid changed result this way in the held '
                             'scene (%s).</p>' % (esc(title), esc(note), esc(fails[case])))
            continue
        kv = lines.get(case)
        cap = ''
        if kv:
            st, fx = kv['stock'].split('@'), kv['fix'].split('@')
            names = {'client0': 'the standing player' if case in ('corpse', 'touch') else 'the player',
                     'world': 'the world', 'none': 'nothing',
                     'client1': 'the corpse' if case == 'corpse' else 'the second player'}
            cap = ('A %s shot. Stock hits %s, %s units along the shot; the fix hits %s, %s units along. The exact '
                   'reference (the centre line, each body counted from where the shot enters its box) gives %s at '
                   '%s units.' % (
                       kv['weapon'], names.get(st[0], st[0]), st[1].split(',along')[1], names.get(fx[0], fx[0]),
                       fx[1].split(',along')[1], names.get(kv['exact'].split(',')[0], kv['exact'].split(',')[0]),
                       kv['exact'].split(',along')[1]))
            if 'stock_dmg' in kv and kv['stock'].startswith('client') and kv['fix'].startswith('client'):
                sl, fl = int(kv['stock_loc']), int(kv['fix_loc'])
                cap += (' Body part: stock %s, the fix %s. Damage of the %s direct hit before armor: stock %s, the fix '
                        '%s (g_locationBasedDamage %s; with the stock table, 1: %s and %s).' % (
                            LOC_NAMES.get(sl, sl), LOC_NAMES.get(fl, fl), kv['weapon'], kv['stock_dmg'], kv['fix_dmg'],
                            kv['dmg_table'], kv['stock_dmg1'], kv['fix_dmg1']))
        parts.append('<h3>%s</h3><p class="note">%s %s</p>' % (esc(title), esc(note), esc(cap)))
        for p in imgs:
            rel = os.path.relpath(p, out.parent).replace(os.sep, '/')
            view = p.stem.rsplit('_', 1)[1]
            parts.append('<figure style="margin:6px 0 14px"><img src="%s" alt="%s, %s" style="width:100%%;border-radius:6px">'
                         '<figcaption class="note">%s</figcaption></figure>' % (esc(rel), esc(title), VIEW_NAMES[view],
                                                                               VIEW_NAMES[view].capitalize()))
    return '\n'.join(parts)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--situations', type=Path, required=True)
    ap.add_argument('--live', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    ap.add_argument('--shots', type=Path, help='folder of in-game pictures (ho_<case>_<view>.jpg) and shots.log')
    a = ap.parse_args()
    fx = fixtures(a.situations)
    lv, rates = live(a.live)
    parts = ['<h1>Hit ordering: where it happens</h1>',
             '<p>Live players are solid to each other, so two living players\' boxes never overlap. The fault needs two '
             'bodies on one shot, so in play it comes from the cases below. Each drawing is one real shot from the lab: '
             'on the left from above, on the right along the shot, with every box the shot passes through. Dashed '
             'squares are player boxes; grey filled ones are corpses. Orange is what the stock server hits, blue what '
             'it hits with <code>sv_g2HitOrder 1</code>.</p>']
    shots = sorted(a.shots.glob('ho_*.jpg')) if a.shots else []
    if shots:
        parts.append(shot_section(a.shots, a.out))

    def first(cond):
        return next((e for e in fx if cond(e)), None)

    def changed(e):
        return e['h0'][0] != e['h1'][0]
    def two_bodies(e):
        return changed(e) and e['h0'][0].startswith('client') and e['h1'][0].startswith('client')

    def past_wall(e):
        L = math.dist(e['start'], e['end'])
        u = [(e['end'][i] - e['start'][i]) / L for i in range(3)]
        return sum((e['h0'][1][i] - e['start'][i]) * u[i] for i in range(3)) > e['wall_d']

    def is_dead(e, name):
        return any(b['dead'] for b in e['bodies'] if name == 'client%d' % b['ent'])
    corpse_note = ('A player dies at a living player\'s feet. Players walk through corpses (CONTENTS_CORPSE), and a dead '
                   'player keeps its hit mesh until it respawns, at least 1.7 s.')
    cases = [
        ('Standing over a fresh corpse: stock hits the corpse', first(
            lambda e: e['fixture'].startswith('corpse') and changed(e) and is_dead(e, e['h0'][0])), corpse_note),
        ('Standing over a fresh corpse: the fix hits the corpse', first(
            lambda e: e['fixture'].startswith('corpse') and changed(e) and is_dead(e, e['h1'][0])), corpse_note),
        ('Two players running side by side', first(lambda e: e['fixture'].startswith('touch_run') and two_bodies(e)),
         'Boxes touching, not overlapping, both in the run animation. A point shot (the disruptor) cannot reach a body '
         'past a box it is still inside, so only the rocket\'s 3 unit box, which makes touching boxes overlap for the '
         'shot, can take the wrong one here.'),
        ('Two players standing side by side', first(lambda e: e['fixture'].startswith('touch_stand') and two_bodies(e)),
         'The same, both standing.'),
        ('Peeking round a corner', first(lambda e: e['fixture'] == 'corner' and e['h0'][0].startswith('client')
                                          and e['h1'][0] == 'world' and e.get('wall_d') and past_wall(e)),
         'A player stands against a wall with 8 units of their box past its end; the shot comes past the end of the '
         'wall.'),
    ]
    for title, e, note in cases:
        if not e:
            parts.append('<h3>%s</h3><p class="note">No shot in this run changed result in this situation.</p>' % esc(title))
            continue
        parts.append(draw(e, title, '%s<br>%s %s, run %d, %s, %s shot from %s.' % (
            note, esc(describe(e)), e['world'], e['run'], e['fixture'], e['weapon'],
            ', '.join('%.0f' % v for v in e['start']))))

    parts.append('<h2>In a bot match, as it was played</h2>')
    if rates:
        parts.append('<p class="note">Eight bots, capture the flag, mp/ctf3 and mp/ctf4. Every few seconds, from each '
                     'living player\'s eye at every other living player in sight, 12 shots at the body; nothing moved or '
                     'posed. "Centre line" means a point trace along the shot hits one of the bodies near the target.</p>')
        parts.append('<div style="overflow-x:auto"><table><tr><th>weapon</th><th>samples</th><th>shots</th><th>result differs</th>'
                     '<th>of which stock hit a corpse</th><th>centre line hits a body</th><th>wrong body, stock</th>'
                     '<th>wrong body, fixed</th><th>end over 16 u off the body, stock</th><th>... fixed</th>'
                     '<th>body part shots</th><th>body part differs from the centre line, stock</th><th>... fixed</th>'
                     '<th>head or not differs, stock</th><th>... fixed</th></tr>')
        for w, t in sorted(rates.items()):
            parts.append('<tr><td>%s</td>%s</tr>' % (esc(w), ''.join('<td>%d</td>' % t.get(k, 0) for k in (
                'samples', 'shots', 'victim_changed', 'stock_hit_corpse', 'exact_rays', 'exact_wrong0', 'exact_wrong1',
                'end_off_body0', 'end_off_body1', 'loc_shots', 'loc_diff0', 'loc_diff1', 'head_diff0', 'head_diff1'))))
        parts.append('</table></div>')
        parts.append('<p class="note">Body part: the hit location the damage code takes from the Ghoul2 surface the '
                     'shot reports (<code>G_LocationBasedDamageModifier</code>), compared with the part the shot\'s '
                     'centre line meets. Counted where all three traces hit the same living body. Not every part '
                     'changes the damage: with this fork\'s <code>g_locationBasedDamage 2</code> only the head (1.3 '
                     'times) and legs and feet (0.7) do. In a second match, stock\'s disruptor damage differed from the '
                     'centre line\'s on 286 of 1814 hits (31% with the stock table, 1), the fix\'s on none (the record '
                     'has the table). The rocket\'s 3 unit box may touch a part the centre line does not, so the fixed '
                     'rocket column is not expected to be 0.</p>')
    shown = 0
    for e in lv:
        if shown >= 3:
            break
        if e['h0'][0] == e['h1'][0] or len(e['bodies']) < 1:
            continue
        shown += 1
        parts.append(draw(e, 'Match shot %d: %s' % (shown, e['world']),
                          '%s %s shot from client %d\'s eye at %s, aimed at client %d.' % (
                              esc(describe(e)), e['weapon'], e['shooter'], ', '.join('%.0f' % v for v in e['start']),
                              e['aim'])))
    if not shown:
        parts.append('<p class="note">No sampled shot in the match changed which body was hit.</p>')
    a.out.write_text('<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><title>Hit ordering: where it happens'
                     '</title><meta name="viewport" content="width=device-width, initial-scale=1"><style>%s</style></head>'
                     '<body><div class="viz-root">%s</div></body></html>' % (CSS, '\n'.join(parts)), encoding='utf-8')
    print(a.out, len(fx), 'fixture examples', len(lv), 'live examples')


if __name__ == '__main__':
    main()
