"""Draws the triangles stock and the fix take for a hit-order picture case, from the server's own numbers.

    python tools/hit_order_triangle.py <client log of tools/hit_order_shots.py> <out.png> [case]

The lab (`hitorder show shoot`, codemp/game/g_hitorder.c) re-traces the chosen shot with the dedicated server's lab
switch sv_g2DebugTri on, once at sv_g2HitOrder 0 and once at 1, and prints the triangles: HITORDER_SHOW_TRI (stock's
radius test) and HITORDER_SHOW_TRI_FIX (the fix's centre-line test). The game's own test lines are thicker than
these triangles, so they are drawn here instead.
"""
import re
import sys
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt

LOC = {1: 'right foot', 2: 'left foot', 3: 'right leg', 4: 'left leg', 5: 'waist', 9: 'chest', 10: 'chest', 11: 'chest',
       12: 'right arm', 13: 'left arm', 16: 'head'}


def main():
    log, out = sys.argv[1], sys.argv[2]
    case = sys.argv[3] if len(sys.argv) > 3 else 'damage'
    tri = fix = show = None
    for line in open(log, encoding='latin1'):
        kv = lambda: dict(re.findall(r'(\w+)=(\S+)', line[line.find('HITORDER_'):]))
        if 'HITORDER_SHOW_TRI case=%s ' % case in line and 'none' not in line:
            tri = kv()
        elif 'HITORDER_SHOW_TRI_FIX case=%s ' % case in line and 'none' not in line:
            fix = kv()
        elif 'HITORDER_SHOW case=%s ' % case in line:
            show = kv()
    if not (tri and fix and show):
        sys.exit('missing HITORDER_SHOW_TRI / _TRI_FIX / HITORDER_SHOW lines for %s' % case)
    v3 = lambda s: np.array([float(x) for x in s.split(',')[:3]])
    S, E = v3(show['start']), v3(show['end'])
    T = np.array([v3(tri[k]) for k in 'abc'])
    TF = np.array([v3(fix[k]) for k in 'abc'])
    P, F = v3(tri['plane_hit']), v3(fix['hit'])
    box = float(show['box_along'])
    sl, fl = int(show['stock_loc']), int(show['fix_loc'])

    # the shot's frame as the engine's radius test builds it (G2_RadiusTracePolys): along the shot, a horizontal axis
    # across it (shot x up) and a third axis across both; its square tube is 1 unit to each side on those two
    d = (E - S) / np.linalg.norm(E - S)
    h = np.cross(d, [0, 0, 1.0]); h /= np.linalg.norm(h)
    v = np.cross(h, d); v /= np.linalg.norm(v)  # points up in the world (v . z > 0): up in the picture is up
    if (T.mean(0) - S) @ h < 0:
        h = -h
    proj = lambda p: np.array([(p - S) @ d, (p - S) @ h, (p - S) @ v])
    t = np.array([proj(p) for p in T])
    tf = np.array([proj(p) for p in TF])
    pa, fa = proj(P)[0], proj(F)[0]

    ORANGE, BLUE, GREEN, PURPLE, GREY, INK = '#e8731a', '#2457d6', '#1f9e46', '#a23bd1', '#9aa0a6', '#202124'
    fig = plt.figure(figsize=(13, 7.6))
    gs = fig.add_gridspec(2, 2, width_ratios=[2.3, 1], height_ratios=[1, 0.5], hspace=0.12, wspace=0.12)
    ax1, ax2, ax3 = fig.add_subplot(gs[0, 0]), fig.add_subplot(gs[0, 1]), fig.add_subplot(gs[1, :])

    # from the side
    ax1.axhspan(-1, 1, color=GREY, alpha=0.18, lw=0)
    ax1.axhline(0, color=INK, lw=1.6)
    ax1.axvline(box, color='#c9a400', lw=1.2, ls=':')
    ax1.text(box - 0.25, -4.4, 'front face of\nthe hit box', ha='right', va='bottom', fontsize=9, color='#8a7000')
    for k in range(3):
        ax1.plot([t[k, 0], pa], [t[k, 2], 0], color=PURPLE, lw=1.0, ls='--')
    ax1.fill(t[:, 0], t[:, 2], color=GREEN, alpha=0.85, zorder=3)
    ax1.fill(tf[:, 0], tf[:, 2], color=BLUE, alpha=0.55, zorder=3, ec=BLUE, lw=1.2)
    ax1.plot(pa, 0, 'o', color=ORANGE, ms=9, zorder=4)
    ax1.plot(fa, 0, 'o', color=BLUE, ms=9, zorder=4, mec='white', mew=1.2)
    ax1.annotate('stock\'s hit: where the green\ntriangle\'s stretched plane\ncrosses the shot (%.1f units)' % pa,
                 (pa, 0), (pa + 0.4, 1.7), fontsize=9.5, color=ORANGE, va='bottom',
                 arrowprops=dict(arrowstyle='-', color=ORANGE, lw=0.8))
    ax1.annotate('the fix\'s hit: inside the head\ntriangle the shot passes\nthrough (%.1f units)' % fa, (fa, 0),
                 (fa - 0.6, 1.7), fontsize=9.5, color=BLUE, va='bottom', ha='right',
                 arrowprops=dict(arrowstyle='-', color=BLUE, lw=0.8))
    ax1.annotate('torso triangle stock kept:\nnever touches the shot', (t[:, 0].mean(), t[:, 2].min()),
                 (t[:, 0].mean() - 7.5, -3.6), fontsize=9.5, color=GREEN, va='top',
                 arrowprops=dict(arrowstyle='-', color=GREEN, lw=0.8))
    ax1.text(pa + 4.5, -0.75, 'its plane, stretched', color=PURPLE, fontsize=9.5)
    ax1.text(238.2, 1.15, 'the radius test\'s tube, 1 unit each side', color='#6b7075', fontsize=9)
    ax1.text(238.2, 0.12, 'the shot', color=INK, fontsize=9.5)
    ax1.set_xlim(min(238, pa - 3.5), max(fa, t[:, 0].max()) + 3)
    ax1.set_ylim(-5.4, 4.6)
    ax1.set_aspect('equal')
    ax1.set_xlabel('units along the shot')
    ax1.set_ylabel('units above the shot')
    ax1.set_title('From the side (height only; the green triangle is also about 1.5 units to the side)',
                  fontsize=10.5, loc='left')

    # looking down the shot
    sq = np.array([[-1, -1], [1, -1], [1, 1], [-1, 1], [-1, -1]])
    ax2.fill(sq[:, 0], sq[:, 1], color=GREY, alpha=0.18, lw=0)
    ax2.plot(sq[:, 0], sq[:, 1], color=GREY, lw=1)
    for k in range(3):
        ax2.plot([0, t[k, 1]], [0, t[k, 2]], color=PURPLE, lw=1.0, ls='--')
    ax2.fill(t[:, 1], t[:, 2], color=GREEN, alpha=0.85)
    ax2.plot(t[:, 1], t[:, 2], 'o', color=GREEN, ms=4)
    ax2.fill(tf[:, 1], tf[:, 2], color=BLUE, alpha=0.55, ec=BLUE, lw=1.2)
    ax2.plot(0, 0, 'o', color=INK, ms=5, zorder=5)
    ax2.text(-0.9, -0.3, 'the shot', fontsize=9.5, color=INK, va='top')
    ax2.text(0.55, -1.45, 'green\'s plane', color=PURPLE, fontsize=9.5, ha='right')
    ax2.text(-2.5, 3.1, 'Green: every corner outside the tube,\nnot all past the same side, so the\nradius test '
             'keeps it. Blue: the shot\ngoes through it.', fontsize=9, color='#3c4043', va='top')
    ax2.set_xlim(-2.6, 3.2)
    ax2.set_ylim(-3.2, 3.2)
    ax2.set_aspect('equal')
    ax2.set_xlabel('units across the shot'); ax2.set_ylabel('units above the shot')
    ax2.set_title('Looking down the shot', fontsize=10.5, loc='left')
    for ax in (ax1, ax2):
        for sp in ('top', 'right'):
            ax.spines[sp].set_visible(False)
        ax.tick_params(colors='#5f6368', labelsize=8.5)

    # the two rules, in steps
    ax3.axis('off')
    stock = ('Stock (sv_g2HitOrder 0)\n'
             '1. Walk the model\'s triangles in stored order; keep each one near the 2-unit tube, up to 16 '
             '(%s kept here).\n'
             '2. For each, the hit point is where its plane, stretched, crosses the shot.\n'
             '3. Take the nearest of those points: %.1f units, from a torso triangle the shot never touches.\n'
             '4. Body part from that triangle: %s, %s damage.' % (tri['records'], pa, LOC.get(sl, sl), show['stock_dmg']))
    fixed = ('The fix (sv_g2HitOrder 1), after the same radius test\n'
             '1. Test again along the shot\'s centre line only: a triangle counts only if the line passes through it '
             '(%s here).\n'
             '2. The hit point is inside that triangle.\n'
             '3. Take the nearest: %.1f units, the %s triangle. Nothing in the world is nearer.\n'
             '4. Body part from that triangle: %s, %s damage.' % (fix['records'], fa, fix['surface'].replace('_', ' '),
                                                                    LOC.get(fl, fl), show['fix_dmg']))
    ax3.text(0.0, 1.0, stock, color=ORANGE, fontsize=10, va='top', transform=ax3.transAxes, wrap=True)
    ax3.text(0.0, 0.44, fixed, color=BLUE, fontsize=10, va='top', transform=ax3.transAxes, wrap=True)

    fig.suptitle('One head shot: the triangle each rule takes (the server\'s numbers, a %s shot)' % show['weapon'],
                 fontsize=12, x=0.02, ha='left')
    fig.savefig(out, dpi=105, bbox_inches='tight')
    print('stock', pa, tri['surface'], 'fix', fa, fix['surface'])


if __name__ == '__main__':
    main()
