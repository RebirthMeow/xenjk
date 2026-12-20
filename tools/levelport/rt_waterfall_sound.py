"""The garden's environmental sounds, one spatial mono loop per emitter.

The mix happens in the game. Independent periods let eddies, gusts and calls
pass in and out of alignment as the listener moves through the garden.
"""

from io import BytesIO

import numpy as np
from scipy import signal
from scipy.interpolate import PchipInterpolator
from scipy.io import wavfile


RATE = 22050
TAU = 2 * np.pi


class _Loop:
    def __init__(self, seed, seconds):
        self.rng = np.random.default_rng(seed)
        self.n = round(seconds * RATE)
        self.t = np.arange(self.n) / RATE

    def band(self, low, high):
        # Warm the filter with the end of the same noise so the filter
        # state across the wrap is continuous, even in the sub-bass.
        src = self.rng.standard_normal(self.n)
        sos = signal.butter(3, [low, high], btype='bandpass', fs=RATE, output='sos')
        wave = signal.sosfilt(sos, np.r_[src[-RATE:], src])[RATE:]
        return wave / wave.std()

    def wander(self, interval):
        count = round(self.n / (RATE * interval))
        knots = self.rng.uniform(-1, 1, count)
        # Repeat neighbours as well as endpoints for matching slopes.
        curve = PchipInterpolator(np.arange(-1, count + 2), np.pad(knots, (1, 2), mode='wrap'))
        return curve(self.t * (RATE * count / self.n))

    def add(self, bus, start, wave):
        start %= self.n
        size = min(self.n - start, len(wave))
        bus[start:start+size] += wave[:size]
        bus[:len(wave)-size] += wave[size:]

    def encode(self, bus, db):
        bus -= bus.mean()
        bus *= (32767 * 10**(db/20)) / bus.std()
        pcm = np.rint(bus + self.rng.triangular(-1, 0, 1, self.n))
        if np.max(np.abs(pcm)) > 32767:
            raise ValueError('Garden loop exceeds PCM range')
        stream = BytesIO()
        wavfile.write(stream, RATE, pcm.astype('<i2'))
        return stream.getvalue()


def _cascade(loop, gains):
    # A slow swell at the foot of the falls with smaller, faster fluctuations
    # in the spray. The two outer curtains carry most of the high frequencies.
    surge = loop.wander(.93)
    bus = np.zeros(loop.n)
    bands = [(42, 118), (108, 297), (290, 790), (740, 1850),
             (1740, 3910), (3600, 7860), (7400, 9750)]
    for i, ((low, high), gain) in enumerate(zip(bands, gains)):
        level = 1 + .12*surge + .11*loop.wander(.65) + (.06 + .02*i)*loop.wander(.12)
        bus += level * gain * loop.band(low, high)
    return bus


def _pool(loop):
    # Air pockets break in clusters. Each bubble rings briefly, rising in
    # pitch as it collapses. Bass bubbles have longer, stronger resonances.
    rng = loop.rng
    froth = .74 + .39*loop.wander(.36) + .21*loop.wander(.081)
    bus = (.38 + .27*froth) * loop.band(290, 1260)
    bus += .17 * froth * loop.band(1450, 5800)
    for start in rng.integers(0, loop.n, round(620 * loop.n / RATE)):
        if rng.random() > froth[start]:
            continue
        f = np.exp(rng.uniform(np.log(265), np.log(3950)))
        decay = rng.uniform(4, 11) / f
        t = loop.t[:round(7*decay*RATE)]
        amp = rng.uniform(.45, 2.4) * np.sqrt(froth[start]) * (730/f)**.29
        wave = np.sin(TAU*f*t*(1 + rng.uniform(.018, .046)*t/decay))
        loop.add(bus, start, amp * wave * (1-np.exp(-f*t)) * np.exp(-t/decay))
    return bus


def _canopy(loop, rustle):
    gust = 1 + .37*loop.wander(1.65) + .10*loop.wander(.41)
    branches = .8*loop.band(72, 390) + .52*loop.band(440, 1580)
    leaves = loop.band(1800, 5800) * (1 + .30*loop.wander(.13) + .14*loop.wander(.025))
    return gust*branches + rustle*gust**1.5*leaves


def _insects(loop, voices):
    # Each insect has its own pitch, pulse spacing and position in the scrub.
    # The softer second voice on each bank carries from farther back.
    rng = loop.rng
    bus = .018 * loop.band(4550, 7530) * (1 + .43*loop.wander(.19))
    for freq, beat, gain in voices:
        start = rng.uniform(.1, 1.8)
        while start < loop.n/RATE:
            hz = freq * rng.uniform(.987, 1.013)
            level = gain * rng.uniform(.38, 1)
            for j in range(rng.integers(2, 6)):
                t = loop.t[:round(beat * RATE * rng.uniform(.39, .64))]
                wave = np.sin(TAU*hz*t*(.981 + .021*t/t[-1]))
                envelope = np.sin(np.pi/2 * np.minimum(1, t/.009))**2
                envelope *= np.sin(np.pi/2 * np.minimum(1, (t[-1]-t)/.012))**2
                loop.add(bus, round(start*RATE), level * wave * envelope * (1 if j else .65))
                start += beat * rng.uniform(.95, 1.05)
            start += rng.uniform(.58, 2.65)
    return bus


def ambience():
    """Return {speaker name: mono PCM WAV bytes}. Gains are RMS dBFS."""
    loops = {}

    def emit(name, seed, seconds, db, synth, *args):
        loop = _Loop(seed, seconds)
        loops[name] = loop.encode(synth(loop, *args), db)

    emit('falls', 40963, 10.7, -24, _cascade, (15, 17, 15, 9, 5, 2, .7))
    emit('veil', 40964, 8.9, -32, _cascade, (2, 6, 10, 9, 7, 4, 1.4))
    emit('spray', 40965, 9.7, -33, _cascade, (1, 4, 7, 9, 8, 6, 2.2))
    emit('pool', 40966, 12.1, -36, _pool)
    emit('leaves', 40967, 15.7, -42, _canopy, .38)
    emit('wind', 40968, 17.9, -38, _canopy, .16)
    emit('cricket', 40969, 16.9, -48, _insects, [(4010, .072, 1), (3610, .091, .41)])
    emit('katydid', 40970, 19.3, -50, _insects, [(5125, .058, .83), (6170, .045, .35)])
    return loops
