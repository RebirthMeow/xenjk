"""Bake periodic koi tracks against the pond's surface velocity field."""

import numpy as np
from scipy.ndimage import gaussian_filter1d


def swim_track(route, sample):
    """Return local XYZ, yaw, roll and effort at eight samples per second.

    The renderer wraps the last sample into the first, taking the shortest
    arc for yaw. Fin strokes and the small oscillation of the torso are
    applied separately so their frequency needn't divide the lap period.
    """
    _, cx, cy, _, rx, ry, period, phase, _ = route
    count = round(8 * period)
    dt = period / count
    time = np.arange(count) * dt

    def smooth(values, seconds):
        return gaussian_filter1d(values, seconds / dt, axis=0, mode='wrap')

    def derivative(values):
        return (np.roll(values, -1, axis=0) - np.roll(values, 1, axis=0)) / (2 * dt)

    def norm(v):
        return np.linalg.norm(v, axis=1)

    # Preserve the original glide and surge through each ellipse.
    u = time * (2 * np.pi / period) + phase
    pulse = np.cos(2 * u + phase)
    a = u + .12 * np.sin(2 * u + phase) + .06 * np.sin(3 * u)
    omega = (2 * np.pi / period) * (1 + .24 * pulse + .18 * np.cos(3 * u))
    pos = np.column_stack((rx * np.cos(a), ry * np.sin(a)))
    tangent = np.column_stack((-rx * np.sin(a), ry * np.cos(a)))
    velocity = tangent * omega[:, None]

    # Compare the flow on either side of the fish. Turn away from the
    # fastest water gradually, keeping within eight units of the safe route.
    x, y = pos.T + np.array([[cx], [cy]])
    slope = np.column_stack((norm(sample(x-10, y)) - norm(sample(x+10, y)),
                             norm(sample(x, y-10)) - norm(sample(x, y+10))))
    strength = np.clip((norm(sample(x, y)) - .15) / .40, 0, 1)
    steer = slope / np.hypot(.15, norm(slope))[:, None]
    dodge = smooth(8 * strength[:, None] * steer, 1.05)
    pos += dodge
    velocity += derivative(dodge)
    forward = velocity / norm(velocity)[:, None]
    current = 40 * smooth(sample(cx + pos[:, 0], cy + pos[:, 1]), .4)
    along = np.sum(forward * current, axis=1)

    # Spend longer upstream, then recover the time on the downstream leg.
    # Integrate seconds per route second and normalize for a seamless lap.
    pace = 1 - .34 * np.tanh(along / 15)
    clock = np.r_[0., np.cumsum((pace + np.roll(pace, -1)) * (.5 * dt))]
    scale = period / clock[-1]
    clock *= scale
    speed = norm(velocity) / (pace * scale)

    # Face into crossflow. In a strong following jet the fish glides with
    # relaxed fins, keeping some headway to avoid flipping about its axis.
    lateral = forward[:, 0] * current[:, 1] - forward[:, 1] * current[:, 0]
    headway = np.maximum(speed - along, .5 * speed)
    # Allow time for the torso to come around, without lagging the turns
    # already present in the authored path.
    crab = np.arctan2(-lateral, headway)
    yaw = np.arctan2(forward[:, 1], forward[:, 0]) + smooth(crab, .58)
    delta = np.roll(yaw, -1) - np.roll(yaw, 1)
    turn = np.arctan2(np.sin(delta), np.cos(delta)) / (2 * dt * pace * scale)
    bank = -.16 * np.tanh(smooth(turn, .35) / .95)
    load = (np.hypot(headway, lateral) - norm(velocity) - 1.2 * along) / 20
    effort = np.clip(.63 + .37 * pulse + .55 * np.tanh(load), .14, 1)

    def uniform(values):
        return np.interp(time, clock, np.r_[values, values[0]])

    # Interpolate the direction vector across the branch cut.
    yaw = np.arctan2(uniform(np.sin(yaw)), uniform(np.cos(yaw)))
    return np.column_stack((uniform(pos[:, 0]), uniform(pos[:, 1]),
                            uniform(1.25 * np.sin(2 * a + phase)),
                            yaw, uniform(bank), uniform(effort)))
