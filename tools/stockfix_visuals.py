#!/usr/bin/env python3
"""Charts for docs/gameplay/records/2026-12-07-stock-fixes.md, drawn from the measured output only.

    python tools/stockfix_visuals.py --evidence <dir> --hitorder <dir> --out <file.html>

<dir> for --evidence holds key_timing_raw.txt (tools/input_timing/run_key_timing.py --out), poll_cost.txt
(tools/input_timing/poll_cost_probe.exe lines) and smooth_lag.txt (tools/smoothing/smooth_lag_harness.exe);
--hitorder is a tools/hit_order_lab.py output folder. Writes one self-contained HTML page (inline SVG, no scripts
fetched). The one drawing that is arithmetic rather than measured says so on the page.
"""
import argparse
import html
import math
import re
from pathlib import Path

STOCK, FIXED, TRUE = 'var(--s2)', 'var(--s1)', 'var(--ink2)'   # orange stock, blue fix, as the in-game pictures
W = 640


def esc(s):
    return html.escape(str(s), quote=True)


class Plot:
    """A small x/y SVG chart: linear axes, recessive grid, marks added by the caller."""

    def __init__(self, x0, x1, y0, y1, w=W, h=300, left=56, right=16, top=16, bottom=44, xlabel='', ylabel='',
                 xticks=None, yticks=None, xfmt=str, yfmt=str):
        self.x0, self.x1, self.y0, self.y1 = x0, x1, y0, y1
        self.w, self.h, self.l, self.r, self.t, self.b = w, h, left, right, top, bottom
        self.parts = []
        g = self.parts
        for v in yticks or []:
            y = self.Y(v)
            g.append('<line x1="%g" x2="%g" y1="%g" y2="%g" class="grid"/>' % (self.l, w - self.r, y, y))
            g.append('<text x="%g" y="%g" class="tick" text-anchor="end">%s</text>' % (self.l - 6, y + 4, esc(yfmt(v))))
        for v in xticks or []:
            x = self.X(v)
            g.append('<line x1="%g" x2="%g" y1="%g" y2="%g" class="axis"/>' % (x, x, h - self.b, h - self.b + 4))
            g.append('<text x="%g" y="%g" class="tick" text-anchor="middle">%s</text>' % (x, h - self.b + 17, esc(xfmt(v))))
        g.append('<line x1="%g" x2="%g" y1="%g" y2="%g" class="axis"/>' % (self.l, w - self.r, h - self.b, h - self.b))
        if xlabel:
            g.append('<text x="%g" y="%g" class="label" text-anchor="middle">%s</text>'
                     % ((self.l + w - self.r) / 2, h - 6, esc(xlabel)))
        if ylabel:
            g.append('<text x="12" y="%g" class="label" text-anchor="middle" transform="rotate(-90 12 %g)">%s</text>'
                     % ((self.t + h - self.b) / 2, (self.t + h - self.b) / 2, esc(ylabel)))

    def X(self, v):
        return self.l + (v - self.x0) / (self.x1 - self.x0) * (self.w - self.l - self.r)

    def Y(self, v):
        return self.h - self.b - (v - self.y0) / (self.y1 - self.y0) * (self.h - self.t - self.b)

    def add(self, s):
        self.parts.append(s)

    def svg(self, title):
        return ('<svg viewBox="0 0 %d %d" role="img" aria-label="%s">%s</svg>'
                % (self.w, self.h, esc(title), ''.join(self.parts)))


def legend(items):
    return '<div class="legend">' + ''.join(
        '<span><i style="background:%s"></i>%s</span>' % (c, esc(n)) for n, c in items) + '</div>'


def table(head, rows):
    return ('<details><summary>Table</summary><table><tr>' + ''.join('<th>%s</th>' % esc(h) for h in head) + '</tr>' +
            ''.join('<tr>' + ''.join('<td>%s</td>' % esc(c) for c in r) + '</tr>' for r in rows) + '</table></details>')


def grouped_bars(cats, series, ymax, yticks, ylabel, yfmt=str, h=260, valfmt='%.1f'):
    """cats: labels; series: [(name, colour, [values])]."""
    p = Plot(0, len(cats), 0, ymax, h=h, yticks=yticks, ylabel=ylabel, yfmt=yfmt)
    n = len(series)
    slot = (p.X(1) - p.X(0))
    bw = min(28, slot * 0.7 / n)
    for i, c in enumerate(cats):
        cx = p.X(i + 0.5)
        p.add('<text x="%g" y="%g" class="tick" text-anchor="middle">%s</text>' % (cx, p.h - p.b + 17, esc(c)))
        for k, (name, col, vals) in enumerate(series):
            v = vals[i]
            x = cx - n * (bw + 2) / 2 + k * (bw + 2)
            y = p.Y(v)
            hgt = max(p.Y(0) - y, 0.0)
            r = min(4, hgt)
            p.add('<path d="M%g,%g v%g a%g,%g 0 0 1 %g,%g h%g a%g,%g 0 0 1 %g,%g v%g z" fill="%s"><title>%s, %s: %s</title></path>'
                  % (x, p.Y(0), -(hgt - r), r, r, r, -r, bw - 2 * r, r, r, r, r, hgt - r, col, esc(c), esc(name),
                     valfmt % v))
            p.add('<text x="%g" y="%g" class="val" text-anchor="middle">%s</text>' % (x + bw / 2, y - 4, valfmt % v))
    return p


# ---------------------------------------------------------------- fix 1

def key_timing(ev):
    raw = (ev / 'key_timing_raw.txt').read_text(errors='replace')
    sums = [dict(re.findall(r'(\w+)=([-\d.]+)', l)) | {'sdl': l.split()[2]}
            for l in raw.splitlines() if l.startswith('SUMMARY')]
    # the per-tap lines of one run: SDL 2.30.7, 8 ms frames, no work
    taps = {0: [], 1: []}
    mode = None
    for l in raw.splitlines():
        m = re.match(r'SDL 2\.30\.7 frame 8 ms work 0 ms taps \d+ in_keyTiming (\d)', l)
        if m:
            mode = int(m.group(1))
            continue
        if l.startswith('SDL ') or l.startswith('SUMMARY'):
            if not l.startswith('SDL 2.30.7 frame 8 ms work 0'):
                mode = None if l.startswith('SDL ') else mode
            if l.startswith('SUMMARY'):
                mode = None
            continue
        if mode is not None and l.startswith('TAP '):
            t = re.search(r'first_cmd=(\d+) \(true (\d+)\) last_cmd=(\d+) \(true (\d+)\)', l)
            taps[mode].append(tuple(int(x) for x in t.groups()))

    out = ['<h2>1. Key timing: <code>in_keyTiming</code></h2>',
           '<p>A key pressed between two frames is counted from the next frame in stock, so the first command after a '
           'press carries almost nothing and the key is credited a frame late. The change is a few milliseconds per '
           'press: too short to see on screen, so these charts show it.</p>']

    # worked example (arithmetic): 8 ms frames, press 2 ms into a frame, held 16 ms
    out.append('<h3>One tap, command by command</h3><p class="note">Worked example (arithmetic, not a recording): 125 fps, '
               'forward pressed 2 ms into a frame and released 16 ms later. Each bar is one command\'s forwardmove '
               '(127 = held for the whole frame).</p>')
    press, release, F = 2.0, 18.0, 8.0
    rows = []
    for k in range(3):
        a, b = k * F, (k + 1) * F
        true = max(0.0, min(b, release) - max(a, press)) / F * 127

        def held(ds, us):
            return max(0.0, min(b, us) - max(a, ds)) / F * 127
        stock = held(math.ceil(press / F) * F, math.ceil(release / F) * F)
        fixed = held(math.floor(press) + 0.5, math.floor(release) + 0.5)
        rows.append(('%g-%g ms' % (a, b), true, stock, fixed))
    p = grouped_bars([r[0] for r in rows], [('True', TRUE, [r[1] for r in rows]),
                                            ('Stock', STOCK, [r[2] for r in rows]),
                                            ('in_keyTiming 1', FIXED, [r[3] for r in rows])],
                     140, [0, 32, 64, 96, 127], 'forwardmove', h=240, valfmt='%.0f')
    out.append(legend([('True (key really down)', TRUE), ('Stock', STOCK), ('in_keyTiming 1', FIXED)]))
    out.append(p.svg('one tap, forwardmove per command'))
    out.append('<p class="note">Stock sends 0 in the frame the key went down and a full 127 in the frame it came up. With '
               'the fix each command carries about the share of its frame the key was down.</p>')

    # measured scatter: first command after a press
    out.append('<h3>First command after each press, measured</h3><p class="note">40 real key taps posted to an SDL '
               'window (SDL 2.30.7, 8 ms frames). On the grey line the command matches the time the key was really '
               'down.</p>')
    p = Plot(0, 127, 0, 127, h=320, xticks=[0, 32, 64, 96, 127], yticks=[0, 32, 64, 96, 127],
             xlabel='true share of the frame (forwardmove)', ylabel='forwardmove the command carried')
    p.add('<line x1="%g" y1="%g" x2="%g" y2="%g" class="ref"/>' % (p.X(0), p.Y(0), p.X(127), p.Y(127)))
    for mode, col, name in ((0, STOCK, 'Stock'), (1, FIXED, 'in_keyTiming 1')):
        for i, (f, ft, l, lt) in enumerate(taps[mode]):
            p.add('<circle cx="%g" cy="%g" r="4.5" fill="%s" class="dot"><title>%s, tap %d: sent %d, true %d</title></circle>'
                  % (p.X(ft), p.Y(f), col, name, i, f, ft))
    out.append(legend([('Stock', STOCK), ('in_keyTiming 1', FIXED)]))
    out.append(p.svg('first command after each press'))
    out.append(table(['mode', 'tap', 'first command', 'true'],
                     [(('stock', 'in_keyTiming 1')[m], i, t[0], t[1]) for m in (0, 1) for i, t in enumerate(taps[m])]))

    # measured stamp lateness
    cases = [('8', '0', '125 fps'), ('8', '3', '125 fps, 3 ms work'), ('4', '1', '250 fps'), ('16', '4', '60 fps')]
    vals = {m: [] for m in '01'}
    rows = []
    for fr, wk, name in cases:
        for m in '01':
            s = [x for x in sums if x['frame'] == fr and x['work'] == wk and x['in_keyTiming'] == m and x['sdl'] == '2.30.7']
            vals[m].append(float(s[0]['mean_stamp_late_ms']))
        rows.append((name, vals['0'][-1], vals['1'][-1]))
    out.append('<h3>How late a press is timed, measured</h3><p class="note">Mean over 40 taps, SDL 2.30.7. SDL 2.0.12 '
               'gave the same within 0.3 ms.</p>')
    out.append(legend([('Stock', STOCK), ('in_keyTiming 1', FIXED)]))
    out.append(grouped_bars([c[2] for c in cases], [('Stock', STOCK, vals['0']), ('in_keyTiming 1', FIXED, vals['1'])],
                            9, [0, 2, 4, 6, 8], 'ms late (mean)', h=240, valfmt='%.1f').svg('stamp lateness'))
    out.append(table(['case', 'stock ms', 'in_keyTiming 1 ms'], rows))

    # cost
    cost = [dict(re.findall(r'(\w+)=([-\d.]+)', l)) for l in (ev / 'poll_cost.txt').read_text().splitlines()
            if l.startswith('COST')]
    order = [('16', '4', '60 fps'), ('8', '0', '125 fps'), ('8', '3', '125 fps, 3 ms work'), ('4', '1', '250 fps'),
             ('3', '1', '333 fps')]
    cv = {m: [] for m in '01'}
    late = {m: [] for m in '01'}
    rows = []
    for fr, wk, name in order:
        r = {}
        for m in '01':
            c = [x for x in cost if x['frame'] == fr and x['work'] == wk and x['in_keyTiming'] == m][0]
            cv[m].append(float(c['wait_cpu_ms_per_s']) + float(c['read_cpu_ms_per_s']))
            late[m].append(float(c['late_max_ms']))
            r[m] = c
        rows.append((name, '%.1f' % cv['0'][-1], '%.1f' % cv['1'][-1], r['0']['reads_per_s'], r['1']['reads_per_s'],
                     r['0']['read_us'], r['1']['read_us'], r['0']['late_max_ms'], r['1']['late_max_ms']))
    out.append('<h3>What the 1 ms reads cost, measured</h3><p class="note">CPU time the frame thread spends waiting '
               'and reading input, per second of play (1000 ms would be one whole core). Stock already spins through '
               'the last millisecond of every wait, which is most of both bars. 10 s per bar, the engine\'s own wait '
               'loop (select on a UDP socket, 1 ms timer) around a hidden SDL window, SDL 2.30.7.</p>')
    out.append(legend([('Stock', STOCK), ('in_keyTiming 1', FIXED)]))
    out.append(grouped_bars([o[2] for o in order], [('Stock', STOCK, cv['0']), ('in_keyTiming 1', FIXED, cv['1'])],
                            130, [0, 25, 50, 75, 100, 125], 'CPU ms per second', h=260).svg('cpu cost of waiting'))
    out.append('<p class="note">The extra reads cost about 1 to 3 microseconds each, 400 to 650 more of them per second. '
               'No frame started late because of the 1 ms slices (largest lateness with the cvar on: %.2f ms).</p>'
               % max(late['1']))
    out.append(table(['case', 'stock CPU ms/s', 'fixed CPU ms/s', 'stock reads/s', 'fixed reads/s', 'stock us/read',
                      'fixed us/read', 'stock latest frame ms', 'fixed latest frame ms'], rows))
    return '\n'.join(out)


# ---------------------------------------------------------------- fix 2

def smoothing(ev):
    txt = (ev / 'smooth_lag.txt').read_text(errors='replace')
    data = {}
    for l in txt.splitlines():
        m = re.match(r'\| ([\d.]+) [^|]*\| (\d+) \((\d+) ms\) \| ([\d.]+) / [\d.]+ \| ([\d.]+) / [\d.]+ \|', l)
        if m:
            data.setdefault(m.group(1), []).append((int(m.group(2)), float(m.group(4)), float(m.group(5))))
    out = ['<h2>2. Smoothing of other players: <code>cg_smoothClientsFPS</code></h2>',
           '<p>Another player is drawn a little behind where the game has them, and in stock how far behind depends on '
           'your frame rate. The effect is a few units, too small to see on one frame, so the second chart draws it to '
           'scale.</p>',
           '<h3>Drawn lag behind the true position, measured</h3><p class="note">Harness running the cgame\'s own update '
           'on a player moving at a steady 300 u/s; ordinary share 0.5. The 0.6 (Speed, Rage) and 0.2 (held) shares '
           'behave the same way and are in the table.</p>']
    pts = data['0.5']
    xs = [1000 / 16, 125, 250, 500]
    p = Plot(0, 520, 0, 18, h=280, xticks=[60, 125, 250, 500], yticks=[0, 4, 8, 12, 16], xlabel='your frame rate (fps)',
             ylabel='lag, ms of motion')
    for idx, col, name in ((1, STOCK, 'Stock'), (2, FIXED, 'cg_smoothClientsFPS 125')):
        path = ' '.join('%s%g,%g' % ('M' if i == 0 else 'L', p.X(x), p.Y(v[idx])) for i, (x, v) in enumerate(zip(xs, pts)))
        p.add('<path d="%s" fill="none" stroke="%s" stroke-width="2"/>' % (path, col))
        for x, v in zip(xs, pts):
            p.add('<circle cx="%g" cy="%g" r="5" fill="%s" class="dot"><title>%s at %d fps: %.2f ms</title></circle>'
                  % (p.X(x), p.Y(v[idx]), col, name, v[0], v[idx]))
    p.add('<text x="%g" y="%g" class="val">stock</text>' % (p.X(70), p.Y(16) - 8))
    p.add('<text x="%g" y="%g" class="val">cg_smoothClientsFPS 125</text>' % (p.X(300), p.Y(8) - 8))
    out.append(legend([('Stock', STOCK), ('cg_smoothClientsFPS 125', FIXED)]))
    out.append(p.svg('drawn lag against frame rate'))
    out.append(table(['share', 'fps', 'stock ms', 'cg_smoothClientsFPS 125 ms'],
                     [(s, f, '%.2f' % a, '%.2f' % b) for s, v in data.items() for f, a, b in v]))

    # to scale: a running player at 300 u/s, the gap in units
    out.append('<h3>To scale: where the player is drawn</h3><p class="note">A player 32 units wide (the bounding box), '
               'running right at 300 u/s. The outline is where the game has them; the filled shape is where you see '
               'them. Lag in units is the measured lag times 300 u/s.</p>')
    sw, sh = W, 220
    s = ['<svg viewBox="0 0 %d %d" role="img" aria-label="drawn position to scale">' % (sw, sh)]
    scale = 6.0   # px per game unit
    rows = [('60 fps, stock', pts[0][1], STOCK), ('125 fps, stock', pts[1][1], STOCK), ('250 fps, stock', pts[2][1], STOCK),
            ('any fps, fixed (125)', pts[0][2], FIXED)]
    for i, (name, ms, col) in enumerate(rows):
        y = 14 + i * 50
        gap = ms / 1000 * 300
        x = 190
        s.append('<text x="8" y="%g" class="tick">%s</text>' % (y + 20, esc(name)))
        s.append('<rect x="%g" y="%g" width="%g" height="28" rx="4" fill="%s" opacity=".85"><title>%s: drawn %.1f u '
                 'behind</title></rect>' % (x - gap * scale, y + 4, 32 * scale, col, esc(name), gap))
        s.append('<rect x="%g" y="%g" width="%g" height="28" rx="4" class="outline"/>' % (x, y + 4, 32 * scale))
        s.append('<text x="%g" y="%g" class="val">%.1f u behind</text>' % (x + 32 * scale + 10, y + 22, gap))
    s.append('</svg>')
    out.append(''.join(s))
    out.append('<p class="note">Drawn 6 pixels per unit. At 60 fps stock draws the player 4.8 units behind, about a '
               'seventh of a body width; at 250 fps 1.2 units. Running right, so the lag shows on the left.</p>')
    return '\n'.join(out)


# ---------------------------------------------------------------- fix 3

def hit_order(hdir):
    examples = []
    totals = {}
    for f in sorted(Path(hdir).glob('*/console.log')):
        world = f.parent.name.replace('hitorder-', '')
        for l in f.read_text(errors='replace').splitlines():
            if 'HITORDER_' not in l:
                continue
            l = l[l.find('HITORDER_'):]
            kv = dict(re.findall(r'(\w+)=(\S+)', l))
            if l.startswith('HITORDER_RESULT'):
                key = re.sub(r'\d+$', '', kv['fixture']), kv['weapon']
                t = totals.setdefault(key, {})
                for k, v in kv.items():
                    if re.fullmatch(r'-?\d+', v):
                        t[k] = t.get(k, 0) + int(v)
            elif l.startswith('HITORDER_EXAMPLE'):
                v = lambda s: [float(x) for x in s.split(',')]
                st, en = v(kv['start']), v(kv['end'])
                d = [en[i] - st[i] for i in range(3)]
                L = math.sqrt(sum(x * x for x in d))

                def hit(s):
                    name, rest = s.split('@')
                    p = rest.split(',')
                    pos = [float(x) for x in p[:3]]
                    return name, sum((pos[i] - st[i]) * d[i] for i in range(3)) / L, float(p[3][1:]) * L
                ref, rf = kv['reference'].split(',f')
                examples.append(dict(world=world, fixture=kv['fixture'], weapon=kv['weapon'], h0=hit(kv['g2HitOrder0']),
                                     h1=hit(kv['g2HitOrder1']), ref=ref, refd=float(rf) * L, length=L))

    out = ['<h2>3. Hit ordering: <code>sv_g2HitOrder</code></h2>',
           '<p>The server decides which body a shot hits by where the shot enters each player\'s box, then looks for the '
           'mesh. Real shots from the lab, drawn along the shot (distance from the shooter in game units). Where '
           'this happens in play, with in-game pictures: '
           '<a href="2026-12-07-hit-order-situations.html">2026-12-07-hit-order-situations.html</a>.</p>']

    def pick(cond):
        for e in examples:
            if cond(e):
                return e
        return None
    picks = [
        ('Two overlapping boxes, a stress test (living players cannot overlap; a player over a corpse can): stock hits '
         'the farther body', pick(
            lambda e: e['fixture'].startswith('overlap') and e['weapon'] == 'disruptor' and e['h0'][0] != e['h1'][0]
            and e['h1'][0].startswith('client') and e['h0'][0].startswith('client') and abs(e['h0'][1] - e['h1'][1]) < 2)),
        ('Player standing against a wall: stock counts a hit inside the wall', pick(
            lambda e: e['h0'][0].startswith('client') and e['h1'][0] == 'world' and e['ref'] == 'world'
            and e['h0'][1] - e['refd'] > 3)),
        ('Stock\'s end point far from the body (the radius test\'s point)', pick(
            lambda e: e['h1'][0].startswith('client') and e['h0'][1] < 100)),
    ]
    for title, e in picks:
        if not e:
            continue
        lo = min(e['h0'][1], e['h1'][1], e['h0'][2], e['refd']) - 6
        hi = max(e['h0'][1], e['h1'][1], e['h0'][2], e['refd']) + 6
        lo = max(lo, 0)
        span = hi - lo
        step = 5 if span < 40 else (10 if span < 120 else 50)
        ticks = [t for t in range(int(math.ceil(lo / step) * step), int(hi) + 1, step)]
        p = Plot(lo, hi, 0, 3, h=170, xticks=ticks, yticks=[], xlabel='distance from the shooter (u)', top=8, bottom=40,
                 left=110)
        rows = [(2.2, 'Stock', STOCK, e['h0']), (1.2, 'sv_g2HitOrder 1', FIXED, e['h1'])]

        def anchor(v):
            f = (v - lo) / (hi - lo)
            return 'end' if f > 0.85 else ('start' if f < 0.15 else 'middle')
        for y, name, col, (who, endd, boxd) in rows:
            p.add('<text x="%g" y="%g" class="tick" text-anchor="end">%s</text>' % (p.l - 8, p.Y(y) + 4, esc(name)))
            p.add('<line x1="%g" x2="%g" y1="%g" y2="%g" class="ref"/>' % (p.X(lo), p.X(hi), p.Y(y), p.Y(y)))
            p.add('<circle cx="%g" cy="%g" r="6" fill="%s" class="dot"><title>%s: hits %s, end point at %.1f u</title></circle>'
                  % (p.X(endd), p.Y(y), col, name, who, endd))
            p.add('<text x="%g" y="%g" class="val" text-anchor="%s">%s at %.1f</text>'
                  % (p.X(endd), p.Y(y) - 11, anchor(endd), esc(who.replace('client', 'player ').replace('world', 'wall')), endd))
            if name == 'Stock':
                p.add('<line x1="%g" x2="%g" y1="%g" y2="%g" stroke="%s" stroke-width="2" stroke-dasharray="3 3"/>'
                      % (p.X(boxd), p.X(boxd), p.Y(y) - 9, p.Y(y) + 9, col))
                p.add('<text x="%g" y="%g" class="tick" text-anchor="%s">box entered %.1f</text>'
                      % (p.X(boxd), p.Y(y) - 13, anchor(boxd), boxd))
        p.add('<text x="%g" y="%g" class="tick">reference (each body alone, and the world): %s at %.1f</text>'
              % (p.l, p.Y(0.35), esc(e['ref'].replace('client', 'player ').replace('world', 'wall')), e['refd']))
        out.append('<h3>%s</h3><p class="note">%s, %s shot, %s fixture.</p>' % (esc(title), e['world'], e['weapon'],
                                                                               e['fixture']))
        out.append(p.svg(title))
    out.append('<p class="note">Most stock wrong-body picks are like the first: the two bodies are a unit or two apart '
               'along the shot, so on screen it is the wrong player taking the damage, not a visibly wrong spot. The '
               'wall hits in the logged examples are body parts 0.2 to about 10 units behind the wall face of a '
               'player standing against it. The far-off end points move where the impact effect is drawn.</p>')

    # counts
    out.append('<h3>All shots, measured</h3><p class="note">Three maps, three lab runs each. Counts of shots, stock '
               'against the fix.</p>')
    order = [('single', 'rocket'), ('pointblank', 'rocket'), ('corner', 'rocket'), ('overlap', 'disruptor'),
             ('overlap', 'rocket')]
    for field, title, ymax, ticks in (
            ('through_world', 'A body hit where the wall is nearer', 1400, [0, 400, 800, 1200]),
            ('wrong_target', 'The farther of two bodies hit', 4500, [0, 1000, 2000, 3000, 4000]),
            ('moved_far', 'End point more than 16 u from the hit', 36000, [0, 10000, 20000, 30000])):
        cats = ['%s %s' % k for k in order]
        a = [totals[k].get(field + '0', 0) for k in order]
        b = [totals[k].get(field + '1', 0) for k in order]
        out.append('<h4>%s</h4>' % esc(title))
        out.append(legend([('Stock', STOCK), ('sv_g2HitOrder 1', FIXED)]))
        out.append(grouped_bars(cats, [('Stock', STOCK, a), ('sv_g2HitOrder 1', FIXED, b)], ymax, ticks, 'shots',
                                h=230, valfmt='%d').svg(title))
    out.append(table(['fixture', 'weapon', 'shots', 'through wall 0/1', 'farther body 0/1', 'end >16 u off 0/1'],
                     [(k[0], k[1], t['rays'], '%d / %d' % (t['through_world0'], t['through_world1']),
                       '%d / %d' % (t['wrong_target0'], t['wrong_target1']),
                       '%d / %d' % (t['moved_far0'], t['moved_far1'])) for k, t in sorted(totals.items())]))
    out.append('<p class="note">The rocket rows are box traces shaped like a rocket fired the full length of the grid. '
               'A real rocket traces only the distance it flies each server frame, so its far-off end points are '
               'shorter in play.</p>')
    return '\n'.join(out)


CSS = """
.viz-root{color-scheme:light;--bg:#ffffff;--ink:#191919;--ink2:#666666;--grid:#e6e6e6;--s1:#257de0;--s2:#f47230;
 font:15px/1.45 system-ui,-apple-system,"Segoe UI",sans-serif;background:var(--bg);color:var(--ink);max-width:700px;margin:0 auto;padding:24px}
@media (prefers-color-scheme: dark){:root:where(:not([data-theme="light"])) .viz-root{color-scheme:dark;--bg:#191919;--ink:#efefef;--ink2:#9c9c9c;--grid:#333333;--s1:#338ced;--s2:#e76624}}
:root[data-theme="dark"] .viz-root{color-scheme:dark;--bg:#191919;--ink:#efefef;--ink2:#9c9c9c;--grid:#333333;--s1:#338ced;--s2:#e76624}
body{margin:0;background:var(--bg)} h1{font-size:22px} h2{font-size:19px;margin-top:40px;border-top:1px solid var(--grid);padding-top:20px}
h3{font-size:16px;margin:26px 0 4px} h4{font-size:14px;margin:16px 0 2px} code{font-size:.95em}
.note{color:var(--ink2);font-size:13px;margin:2px 0 8px} svg{width:100%;height:auto;display:block}
svg text{fill:var(--ink2);font-size:11px} svg .val{fill:var(--ink);font-size:11px} svg .label{font-size:12px}
.grid{stroke:var(--grid);stroke-width:1} .axis{stroke:var(--ink2);stroke-width:1} .ref{stroke:var(--ink2);stroke-width:1;stroke-dasharray:4 4;opacity:.6}
.dot{stroke:var(--bg);stroke-width:2} .outline{fill:none;stroke:var(--ink);stroke-width:2;stroke-dasharray:4 3}
.legend{display:flex;gap:16px;font-size:13px;color:var(--ink2);margin:4px 0} .legend i{display:inline-block;width:10px;height:10px;border-radius:2px;margin-right:6px}
details{font-size:12px;color:var(--ink2);margin:4px 0 12px} table{border-collapse:collapse;margin-top:6px} td,th{border-bottom:1px solid var(--grid);padding:2px 8px;text-align:right}
"""


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--evidence', type=Path, required=True)
    ap.add_argument('--hitorder', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    a = ap.parse_args()
    body = '\n'.join([
        '<h1>Three stock faults, shown</h1>',
        '<p>Charts for <code>docs/gameplay/records/2026-12-07-stock-fixes.md</code>. Everything here was measured '
        'except the one worked example, which says so. Hover a mark for its value; each chart has its numbers in a '
        'table under it.</p>',
        key_timing(a.evidence), smoothing(a.evidence), hit_order(a.hitorder)])
    a.out.write_text('<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><title>Three stock faults, shown</title>'
                     '<meta name="viewport" content="width=device-width, initial-scale=1"><style>%s</style></head>'
                     '<body><div class="viz-root">%s</div></body></html>' % (CSS, body), encoding='utf-8')
    print(a.out)


if __name__ == '__main__':
    main()
