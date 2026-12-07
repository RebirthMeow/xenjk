"""Draws the triangle stock's radius test took for a hit-order picture case (python tools/hit_order_triangle.py <client log> <out.png>).
Diagram of the triangle stock's radius test took for the damage case, from the server's numbers
(HITORDER_SHOW_TRI and HITORDER_SHOW lines of .codex-research/hitshots-20261207-g)."""
import re
import sys
import numpy as np
import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt

log, out = sys.argv[1], sys.argv[2]
tri = show = None
for line in open(log, encoding='latin1'):
    if 'HITORDER_SHOW_TRI case=damage' in line:
        tri = dict(re.findall(r'(\w+)=(\S+)', line[line.find('HITORDER_'):]))
    if 'HITORDER_SHOW case=damage' in line:
        show = dict(re.findall(r'(\w+)=(\S+)', line[line.find('HITORDER_'):]))
v3 = lambda s: np.array([float(x) for x in s.split(',')[:3]])
S, E = v3(show['start']), v3(show['end'])
T = np.array([v3(tri['a']), v3(tri['b']), v3(tri['c'])])
P = v3(tri['plane_hit'])
F = v3(show['fix'].split('@')[1])
box = float(show['box_along'])

# the shot's frame, as the engine's radius test builds it (G2_RadiusTracePolys): along the shot, a horizontal axis
# across it (shot x up), and a third axis across both; the test's square tube is 1 unit to each side on the two
d = (E - S) / np.linalg.norm(E - S)
h = np.cross(d, [0, 0, 1.0]); h /= np.linalg.norm(h)
v = np.cross(d, h); v /= np.linalg.norm(v)
if (T.mean(0) - S) @ v < 0:
    v = -v
if (T.mean(0) - S) @ h < 0:
    h = -h
proj = lambda p: ((p - S) @ d, (p - S) @ h, (p - S) @ v)
t = np.array([proj(p) for p in T])
pa, fa = proj(P)[0], proj(F)[0]

ORANGE, BLUE, GREEN, PURPLE, GREY, INK = '#e8731a', '#2457d6', '#1f9e46', '#a23bd1', '#9aa0a6', '#202124'
fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(12.5, 5.2), gridspec_kw=dict(width_ratios=[2.3, 1]))
fig.patch.set_facecolor('white')

# left: from the side of the shot
ax1.axhspan(-1, 1, color=GREY, alpha=0.18, lw=0)
ax1.axhline(0, color=INK, lw=1.6)
ax1.axvline(box, color='#c9a400', lw=1.2, ls=':')
ax1.text(box - 0.25, 2.9, 'front face of\nthe hit box', ha='right', va='bottom', fontsize=9, color='#8a7000')
for k in range(3):
    ax1.plot([t[k, 0], pa], [t[k, 2], 0], color=PURPLE, lw=1.0, ls='--')
ax1.fill(t[:, 0], t[:, 2], color=GREEN, alpha=0.85, zorder=3)
ax1.plot(pa, 0, 'o', color=ORANGE, ms=9, zorder=4)
ax1.plot(fa, 0, 'o', color=BLUE, ms=9, zorder=4)
ax1.annotate('stock: where the triangle\'s plane,\nstretched, crosses the shot\n(%.1f units along): "chest", 30 damage' % pa,
             (pa, 0), (pa + 0.4, -1.8), fontsize=9.5, color=ORANGE, va='top',
             arrowprops=dict(arrowstyle='-', color=ORANGE, lw=0.8))
ax1.annotate('the fix: where the shot\nmeets the head (%.1f): 39 damage' % fa, (fa, 0), (fa - 0.6, -1.8),
             fontsize=9.5, color=BLUE, va='top', ha='right', arrowprops=dict(arrowstyle='-', color=BLUE, lw=0.8))
ax1.annotate('the torso triangle the server kept:\nnever touches the shot', (t[:, 0].mean(), t[:, 2].max()),
             (t[:, 0].mean() - 7, 3.0), fontsize=9.5, color=GREEN,
             arrowprops=dict(arrowstyle='-', color=GREEN, lw=0.8))
ax1.text(pa + 4.5, 0.55, 'its plane, stretched', color=PURPLE, fontsize=9.5)
ax1.text(238.2, 1.15, 'the test\'s tube, 1 unit each side', color='#6b7075', fontsize=9)
ax1.text(238.2, 0.12, 'the shot', color=INK, fontsize=9.5)
ax1.set_xlim(238, 259.5)
ax1.set_ylim(-4.8, 4.4)
ax1.set_aspect('equal')
ax1.set_xlabel('units along the shot from the muzzle')
ax1.set_ylabel('units above the shot')
ax1.set_title('From the side (height only: the triangle is also about 1.5 units to the side)', fontsize=10.5, loc='left')

# right: looking down the shot
sq = np.array([[-1, -1], [1, -1], [1, 1], [-1, 1], [-1, -1]])
ax2.fill(sq[:, 0], sq[:, 1], color=GREY, alpha=0.18, lw=0)
ax2.plot(sq[:, 0], sq[:, 1], color=GREY, lw=1)
ax2.plot(0, 0, 'o', color=INK, ms=6)
ax2.text(0.08, -0.22, 'the shot', fontsize=9.5, color=INK, va='top')
for k in range(3):
    ax2.plot([0, t[k, 1]], [0, t[k, 2]], color=PURPLE, lw=1.0, ls='--')
ax2.text(0.55, 1.3, 'its plane', color=PURPLE, fontsize=9.5, ha='right')
ax2.fill(t[:, 1], t[:, 2], color=GREEN, alpha=0.85)
for k, nm in enumerate('abc'):
    ax2.plot(t[k, 1], t[k, 2], 'o', color=GREEN, ms=4)
ax2.text(-2.5, -1.25, 'Each corner is outside the tube,\nbut not all past the same side,\nso the test keeps the triangle.',
         fontsize=9, color='#3c4043', va='top')
ax2.set_xlim(-2.6, 3.2)
ax2.set_ylim(-2.6, 3.2)
ax2.set_aspect('equal')
ax2.set_xlabel('units across the shot')
ax2.set_title('Looking down the shot', fontsize=11, loc='left')
for ax in (ax1, ax2):
    for sp in ('top', 'right'):
        ax.spines[sp].set_visible(False)
    ax.tick_params(colors='#5f6368', labelsize=8.5)
fig.suptitle('The triangle stock\'s radius test took for the head shot (server numbers, %s surface)' % tri['surface'],
             fontsize=12, x=0.02, ha='left')
fig.tight_layout()
fig.savefig(out, dpi=110)
print('gap', tri['gap'], 'along', pa, fa)
