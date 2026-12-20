"""Currents shared by the water material, floating props and swimming koi.

Use closed streamlines in the lee of each cascade. Their slow return lanes
keep debris in the pond, with no respawns or instantaneous changes of course.
Motion is baked on the level's clock so the primary view, reflections, lights
and ray tracing all evaluate identical poses after a seek.
"""
import math

import numpy as np
from scipy.ndimage import gaussian_filter1d, map_coordinates

from rt_waterfall_school import swim_track

TAU = math.tau
# Centre, radii, circulation, top speed (game units/s), sideways shear.
# The two larger vortices turn together under the main jet. The smaller
# ones catch leaves beside the spray from the side streams.
EDDIES = [(44, 272, 27, 68, 1, 30, -.10), (-43, 260, 26, 76, -1, 26, .12),
          (-185, 288, 12, 23, -1, 22, -.10), (185, 237, 13, 20, 1, 15, .14)]
# Lantern index -> (eddy, fractional streamline radius, initial angle)
RAFTS = {8: (0, .94, 1.), 5: (1, .94, -3.29)}


def circulate(x, y, vx, vy):
    """Turn the outflow back through sheltered lanes in the clear water."""
    for cx, cy, rx, ry, sign, speed, shear in EDDIES:
        v = (y-cy)/ry
        u = (x-cx-shear*(y-cy))/rx
        radius = np.hypot(u, v)
        # Tangent to the sheared ellipse. Advection in the shader is
        # ~40 units/s at unit flow. The inside leg takes the fastest water.
        tx, ty = sign*(-rx*v + shear*ry*u), sign*ry*u
        gain = (.49-.32*sign*u + .19*v) * speed/40
        gain = np.clip(gain, .055, .96) / np.maximum(ry*.26, np.hypot(tx, ty))
        f = np.clip((1.55-radius)/.38, 0, 1)
        blend = f*f*(3-2*f)
        vx += blend*(tx*gain-vx)
        vy += blend*(ty*gain-vy)


def course(period, keys):
    assert 4 <= len(keys) <= 4096 and keys.shape[1] == 6 and np.isfinite(keys).all()
    return 'course %.7g %d ' % (period, len(keys)) + ' '.join('%.5g' % x for x in keys.ravel())


def ride(origin, part, phase, joint=(0, 0, 0)):
    return 'ride ' + ' '.join('%.8g' % x for x in (*origin, part, *joint, phase))


class Pond:
    def __init__(self, field, bounds, wz):
        x0, x1, y0, y1 = bounds
        self.grid = (x0, y0, field.shape[1]/(x1-x0), field.shape[0]/(y1-y0))
        self.flow = (field[:, :, :2].astype(float)-128)/127.5
        self.flow[field[:, :, :2] == 127] = 0.
        self.wz = wz
        self.lines = ['pond %g %g %g %g' % (x0, y0, max(x1-x0,y1-y0)/12, wz)]
        self.rng = np.random.default_rng(703)

    def sample(self, x, y):
        x0, y0, sx, sy = self.grid
        coords = [(np.atleast_1d(y)-y0)*sy-.5, (np.atleast_1d(x)-x0)*sx-.5]
        return np.column_stack([map_coordinates(channel, coords, order=1)
                                for channel in self.flow.transpose(2, 0, 1)])

    def swimmer(self, route):
        self.lines.append(course(route[6], swim_track(route, self.sample)))

    def whirl(self, index, radius, phase, heavy):
        cx, cy, rx, ry, sign, _, shear = EDDIES[index]
        a = phase + sign*np.linspace(0, TAU, 512, endpoint=False)
        y = cy + radius*ry*np.sin(a)
        x = cx + radius*rx*np.cos(a) + shear*(y-cy)
        # Integrate travel time using the very same quantized field the
        # water material sees. Smooth acceleration for the heavier rafts.
        speed = np.linalg.norm(self.sample(x, y), axis=1)*40
        speed = gaussian_filter1d(speed, 13 if heavy else 3, mode='wrap')
        ds = np.hypot(np.roll(x,-1)-x, np.roll(y,-1)-y)
        dt = ds / np.maximum(1.5, speed*(.69 if heavy else .97))
        clock = np.r_[0., np.cumsum(dt)]
        period = clock[-1]
        t = np.arange(math.ceil(period*9))
        s = t*period/len(t)
        p = np.column_stack([np.interp(s, clock, np.r_[v, v[0]]) for v in (x,y)])
        if heavy:
            p = gaussian_filter1d(p, 3.7, axis=0, mode='wrap')
        return period, p

    def floater(self, origin, part, phase, radius, lane=None):
        """0 lantern, 5 tethered plant, 6 loose maple leaf."""
        x, y, _ = origin
        pad, leaf = part == 5, part == 6
        if lane is not None:
            period, pos = self.whirl(*lane, heavy=not leaf)
            u = TAU*np.arange(len(pos))/len(pos)
            dx, dy = pos.T - np.array([[x],[y]])
        else:
            period = self.rng.uniform(7,12) if pad else self.rng.uniform(24,43)
            u = np.linspace(0, TAU, math.ceil(period*7), endpoint=False)
            # In the shallows, wind and long low swells dominate. Lily
            # stems flex in the current but stay within one unit of home.
            ax, ay = self.sample(x, y)[0]
            if pad:
                dx = .34*np.sin(u+phase) + .52*ax
                dy = .27*np.sin(2*u+phase) + .52*ay
            else:
                r = radius*(.57+.14*np.sin(3*u+phase))
                dx = r*np.cos(u+phase)
                dy = .86*r*np.sin(u+phase)
        flow = self.sample(x+dx, y+dy)
        f = np.linalg.norm(flow, axis=1)
        a = round(period/2.65)*u + phase
        b = round(period/1.68)*u + 2*phase
        # A rocking raft has a longer response than a skimming leaf.
        bob = (.09 if pad else .13 if leaf else .28) + (.17 if leaf else .42)*f
        z = bob*(.67*np.sin(a)+.33*np.sin(b))
        tilt = (.010 if pad else .022 if leaf else .029) + .074*f
        roll = tilt*(.71*np.cos(a) + .29*np.sin(b))
        pitch = tilt*(.74*np.sin(b) + .26*np.cos(a+phase))
        if lane is not None:
            # A leaf spins in the shear. Rafts yaw slowly with the main turn.
            sign = EDDIES[lane[0]][4]
            # The tangent completes one turn even where two pockets meet.
            vx = np.roll(dx,-1)-np.roll(dx,1)
            vy = np.roll(dy,-1)-np.roll(dy,1)
            heading = np.unwrap(np.arctan2(vy, vx))
            yaw = (sign*u + .32*(heading-heading[0]-sign*u)) if not leaf else (
                heading-heading[0] + sign*u + .42*np.sin(3*u+phase))
        else:
            yaw = (.045 if pad else .78 if leaf else .54)*np.sin(u + phase)
            if not pad:
                yaw += .19*math.sin(phase)*np.sin(2*u)
        yaw = np.arctan2(np.sin(yaw), np.cos(yaw))
        self.lines.extend([course(period, np.column_stack((dx,dy,z,yaw,roll,pitch))),
                           ride(origin, part, phase)])
