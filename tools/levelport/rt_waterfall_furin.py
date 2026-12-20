"""Hollow cast wind bells with pendulum strikers and painted paper sails."""
from io import BytesIO
import math

import numpy as np
from scipy.io import wavfile

import rt_waterfall_art as A
from rt_showcase import q2g
from rt_waterfall_current import course, ride
from rt_waterfall_sound import RATE, ambience

ROOT = 'sound/rt_waterfall/'
LENGTH, HINGE = 5.75, 9.3     # pivot to striker, pivot to sail
LIMIT = math.asin((3.2 - 1.1) / LENGTH)   # inside radius minus striker radius
FPS = 50


def swing(period, gusts):
    """Integrate a driven pendulum against the flared lip, with a light,
    separately hinged sail. Return the actual contact frames and speeds.
    A full warm-up cycle removes the initial transient at the loop seam.
    """
    n = FPS * period
    t = np.arange(n) / FPS
    phase = 2 * np.pi * t / period
    wind = .045*np.sin(phase*17) + .03*np.cos(phase*31) + .02*np.sin(phase*53)
    for centre, force, width in gusts:
        dt = (t-centre+period/2) % period - period/2
        wind += force*np.exp(-.5*(dt/width)**2)
    theta = velocity = tail = speed = 0.
    angle = np.empty(n)
    sail = np.empty(n)
    hits = []
    # Effective pendulum length includes the weight of the tag. Four
    # substeps keep the ringing after a glancing strike well resolved.
    step = 1/(4*FPS)
    for i in range(2*n):
        j = i % n
        for _ in range(4):
            velocity += step*(52*(wind[j]-math.sin(theta)) - 3.8*velocity)
            theta += step*velocity
            if abs(theta) >= LIMIT:
                theta = math.copysign(LIMIT, theta)
                if i >= n and abs(velocity) > .48:
                    hits.append((j, abs(velocity)))
                velocity *= -.42
            speed += step*(87*(1.6*wind[j]+.22*theta-tail)-7*speed)
            tail += step*speed
        angle[j], sail[j] = theta, tail

    # Rz Ry Rx. Negative pitch carries the point below the pivot east.
    zero = np.zeros(n)
    rod = np.column_stack([zero, zero, zero, zero, zero, -angle])
    twist = .24*np.sin(phase*9) + .19*np.cos(phase*19) + .34*sail
    ribbon = np.column_stack([HINGE*np.sin(angle), zero, HINGE*(1-np.cos(angle)),
                              twist, .12*np.sin(phase*27), -sail])
    return rod, ribbon, hits


def strike(freq, hard):
    """Inharmonic shell modes with a split fundamental and a brief wooden tap."""
    t = np.arange(4*RATE) / RATE
    rng = np.random.default_rng(int(freq))
    y = np.zeros_like(t)
    for ratio, gain, decay in [(1, 1, .95), (2.68, .23, .49), (4.91, .115, .24),
                               (6.34, .057, .11), (8.74, .025, .06)]:
        phase = 2*np.pi*freq*ratio*t
        y += gain*np.exp(-t/decay)*(.63*np.sin(phase)+.37*np.sin(phase*1.0018))
    y += rng.normal(size=len(t))*.13*np.exp(-t/.003)
    y *= (1-np.exp(-t/.0014))*np.minimum(1, (t[-1]-t)/.12)
    # Faint, dark returns from the stones and bridge.
    for delay, gain in [(.031, .094), (.083, .051), (.135, .028)]:
        d = round(delay*RATE)
        y[d:] += gain*y[:-d]
    y *= (.15 if hard else .092)/np.max(abs(y))
    out = BytesIO()
    wavfile.write(out, RATE, np.rint(32767*y).astype('<i2'))
    return out.getvalue()


def speakers(level, impacts):
    positions = {name: (x, y, z+25) for name, (x, y, z, *_) in
                 zip(('falls', 'veil', 'spray'), impacts)}
    positions.update(pool=(-62, -152, 1), leaves=(328, -492, 130),
                     wind=(-462, -155, 175), cricket=(-269, -462, 14),
                     katydid=(243, -271, 17))
    for name, pos in positions.items():
        level.w.node('garden_'+name, translation=q2g(pos),
                     extras={'lp': 'entity', 'classname': 'target_speaker',
                             'spawnflags': '1', 'noise': ROOT+name+'.wav'})


# Ease between long lulls and a few double strikes. Different periods
# keep the two bells from answering one another on a fixed rhythm.
BELLS = [
    ('path', 883, 47, [(3.3, .45, .19), (4., -.31, .14), (12.2, -.38, .21),
                       (19.1, .315, .22), (27.7, .48, .17), (28.45, -.41, .17),
                       (36.6, -.29, .3), (42.4, .405, .2)]),
    ('bridge', 662, 53, [(6.9, -.42, .19), (15.8, .48, .16), (16.52, -.39, .2),
                         (23.5, -.27, .26), (31., -.46, .22), (39.1, .39, .2),
                         (48.3, -.42, .17), (49.1, .31, .16)])]


def pack(z, src, name):
    signals = src / (name+'.signals')
    if not signals.exists() or 'maps/'+signals.name in z.namelist():
        return
    z.write(signals, 'maps/'+signals.name)
    for key, wav in ambience().items():
        z.writestr(ROOT+key+'.wav', wav)
    for key, freq, *_ in BELLS:
        for hard in (0, 1):
            z.writestr(ROOT+key+str(hard)+'.wav', strike(freq, hard))


def tanzaku():
    """Indigo and cinnabar on washi. A gilt moon, misty ridges and seigaiha."""
    y, x = np.mgrid[:512, :128]/128
    base = np.empty((*x.shape, 3))
    base[:] = (252, 224, 171)
    gold = (255, 190, 72)
    red = (208, 42, 19)
    base[np.hypot(x-.52, y-.94) < .334] = red
    base[np.hypot(x-.52, y-.94) < .26] = gold
    for i, colour in enumerate([(148, 158, 150), (65, 109, 121), (23, 52, 81)]):
        ridge = 1.39 + .32*i + .21*np.sin(4*x+2*i) + .035*np.cos(17*x+i)
        base[y > ridge] = colour
    for i in range(10):
        r = np.hypot((x+.14*(i%2)) % .28-.14, y-2.62-i*.14)
        base[r < .183] = (17, 49, 72)
        base[(r < .18) & (r % .045 < .013)] = (227, 186, 111)
    edge = np.minimum(x, 1-x)
    base[(edge < .043) | (y < .18) | (y > 3.78)] = red
    base[(abs(edge-.065) < .009) | (abs(y-.235) < .014) | (abs(y-3.72) < .014)] = gold
    base[np.hypot(x-.5, y-.13) < .075] = gold
    base[np.hypot(x-.5, y-.13) < .037] = (58, 29, 16)
    fibres = A.tex_fbm(x.shape, (75, 9), 311, 3)
    return base*(.84+.27*fibres[..., None])


def paper(pivot):
    points, uv, faces = [], [], []
    for i in range(17):
        v = i/16
        for x in (-1, 1):
            points.append(pivot + [1.73*x, .55*np.sin(6*v)+x*.41*v, -13.84*v])
            uv.append(((x+1)/2, v))
        if i:
            a = 2*i-2
            faces.extend([(a, a+2, a+1), (a+1, a+2, a+3)])
    points = np.array(points)
    return A.mesh(points, A.smooth_normals(points, np.array(faces)), uv, faces)


def build(level, add, instance, ground, deck):
    brass, iron, red = (level.mat['wf_'+key] for key in ('brass', 'iron', 'lacquer'))
    tag = level.material('wf_tanzaku', image=A.png(tanzaku()), double_sided=True, rough=.83)
    # The thin washi passes light from the lantern behind it. A small
    # warm transmission floor keeps the ink legible on the unlit face.
    level.w.doc['materials'][tag]['emissiveFactor'] = [.155, .115, .082]
    cord = lambda p, q, r: A.tube([p, q], [r, r], seg=8)
    tracks, cues = [], ['xsig 1 0']
    # Hang from the west roof tile of the path lantern and the underside
    # of the chochin bracket on the south rail. No new collision solids.
    anchors = [(47-.72*30.5, -437, ground-1+.72*92), (-152, 49, deck+40)]
    for (name, _, period, gusts), anchor in zip(BELLS, anchors):
        origin = np.array(anchor) - [0, 0, 5]
        sail = origin - [0, 0, HINGE]
        add(red, cord(anchor, origin, .17), 'furin')
        # Cast from the inside out, with an open mouth, raised bands and studs.
        add(brass, A.lathe(origin, [(0, 0), (1.7, -.48), (2.71, -1.45), (3.05, -3),
            (3.2, -5.35), (3.2, -5.95), (3.38, -6.11), (3.79, -6.09), (3.86, -5.72),
            (3.64, -5.45), (3.4, -3.7), (3.34, -2.32), (3.1, -1.18),
            (2.68, -.47), (1.63, .32), (.74, .55), (.58, 1.42), (0, 1.5)], seg=36), 'furin')
        for h, r in [(-5.25, 3.63), (-4.92, 3.59), (-2.22, 3.35), (-1.94, 3.33)]:
            add(iron, A.lathe(origin, [(r-.11,h-.12), (r+.09,h), (r-.11,h+.12)], seg=32), 'furin')
        for a in np.arange(12)*np.pi/6:
            p = origin+[3.38*math.cos(a), 3.38*math.sin(a), -3.51]
            add(brass, A.lathe(p, [(.03,-.38), (.32,-.18), (.38,0), (.32,.18), (.03,.38)], seg=8), 'furin')
        ball = A.lathe(origin-[0, 0, LENGTH], [(.01,-1.09), (.86,-.83), (1.1,-.25),
                       (1.1,.25), (.86,.83), (.01,1.09)], seg=16)
        instance(level, name+'_striker', origin, [(red, cord(origin, sail, .125)), (iron, ball)])
        knot = A.lathe(sail, [(.09,-.47), (.44,-.21), (.45,.23), (.12,.59)], seg=12)
        instance(level, name+'_sail', sail, [(tag, paper(sail)), (brass, knot)])
        rod, ribbon, hits = swing(period, gusts)
        tracks.extend([course(period, rod), ride(origin, 5, 0),
                       course(period, ribbon), ride(sail, 5, 0)])
        for frame, speed in hits:
            path = ROOT+name+str(int(speed > 1.33))+'.wav'
            cues.append('cue %d %d %.3f %.3f %.3f %s' %
                        (period*1000, frame*1000//FPS, *(origin-[0,0,LENGTH]), path))
    return tracks, cues
