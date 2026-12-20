"""Read-only collision checks for the compiled waterfall garden.

Run with python -I tools/levelport/check_waterfall_collision.py path/to/zz_rt_waterfall.pk3
Tests the world brush planes directly, without movement physics, trace epsilon
or renderer geometry. Heights are contact Z at the feet, not player origin Z.
"""

import argparse
import math
import struct
import zipfile


SOLID = 0x1
PLAYERCLIP = 0x10
POINT = ((0, 0, 0), (0, 0, 0))
PLAYER = ((-15, -15, -24), (15, 15, 40))


def world_brushes(pk3):
    with zipfile.ZipFile(pk3) as pack:
        bsp = pack.read('maps/rt_waterfall.bsp')
    if bsp[:8] != b'RBSP\x01\0\0\0':
        raise ValueError('Expected a Raven RBSP v1 map')

    def lump(index, fmt):
        start, size = struct.unpack_from('<ii', bsp, 8 + index * 8)
        return list(struct.iter_unpack('<' + fmt, bsp[start:start + size]))

    shaders = lump(1, '64sII')
    planes = lump(2, '4f')
    first, count = lump(7, '6f4i')[0][-2:]
    brushes = lump(8, '3i')
    sides = lump(9, '3i')
    for offset, length, shader in brushes[first:first + count]:
        contents = shaders[shader][2]
        if length and contents & (SOLID | PLAYERCLIP):
            yield [planes[i] for i, _, _ in sides[offset:offset + length]]


def expand(brushes, bounds):
    """Offset each plane by the support of the reflected trace box."""
    def plane(nx, ny, nz, dist):
        normal = nx, ny, nz
        return normal, dist - sum(n * bounds[n < 0][i] for i, n in enumerate(normal))

    return [[plane(*p) for p in brush] for brush in brushes]


def trace(brushes, origin, axis, distance):
    """First contact coordinate of an axis-aligned sweep, or None on miss."""
    best = abs(distance)
    sign = math.copysign(1, distance)
    for brush in brushes:
        enter, leave = 0., best
        for normal, dist in brush:
            gap = dist - (normal[0]*origin[0] + normal[1]*origin[1] + normal[2]*origin[2])
            speed = normal[axis] * sign
            if speed < 0:
                enter = max(enter, gap / speed)
            elif speed > 0:
                leave = min(leave, gap / speed)
            elif gap < 0:
                break
            if enter > leave:
                break
        else:
            best = enter
    if best < abs(distance):
        return origin[axis] + sign * best
    return None


def deck(x):
    # 440-unit half span, 120-unit rise. Allow the chords of the compiled arc.
    radius = (440**2 + 120**2) / 240
    return 120 - radius + math.sqrt(radius**2 - x**2)


def check(pk3):
    brushes = list(world_brushes(pk3))
    print(f'{pk3} ({len(brushes)} solid or playerclip world brushes)')
    point, player = expand(brushes, POINT), expand(brushes, PLAYER)
    failures = 0

    def expect(label, value, low, high):
        nonlocal failures
        ok = value is not None and low <= value <= high
        failures += not ok
        detail = 'miss' if value is None else f'{value:.2f}'
        print(f'{"PASS" if ok else "FAIL"} {label} {detail}  expected [{low:.1f}, {high:.1f}]')

    def support(label, x, y, low, high, box_high):
        hit = trace(point, (x, y, 240), 2, -400)
        origin = trace(player, (x, y, 240), 2, -400)
        feet = None if origin is None else origin + PLAYER[0][2]
        expect(label + ' point Z', hit, low, high)
        expect(label + ' player feet Z', feet, low, box_high)
        return feet

    # 2026-12-20 screenpos reports. The old flat collision put the player
    # inside the rail, inside a moss cap (mesh Z ~23), and below the bank
    # (ground_z ~-6). Also probe the dry bank under the third crosshair.
    z = deck(-110.07) + 46
    support('bridgeissue1', -110.07, 175.89, z-5, z+5, z+8)
    support('rockcollision', 16.42, -260.69, 15, 30, 34)
    support('groundcollision', -324.88, -147.57, -13, 1, 6)
    support('groundcollision crosshair', -324.88, -221.27, -6, 6, 10)

    # Walk sideways from the deck centre. First contact must be close to
    # the inside face of each rail, leaving both halves of the lane open.
    for x in (-380, -285, -190, -110.07, 0, 110, 190, 285, 380):
        label = f'bridge X={x:g}'
        z = deck(x)
        feet = support(label, x, 120, z-3, z+3, deck(max(0, abs(x)-15))+4)
        if feet is None:
            continue
        start = (x, 120, feet - PLAYER[0][2] + 1)
        for sign, side in ((-1, 'south'), (1, 'north')):
            y = trace(player, start, 1, sign * 80)
            expected = 120 + sign * (54 - 3 - 15)
            expect(f'{label} {side} stop Y', y, expected-5, expected+5)
    print(f'{failures} failed checks')
    return int(failures != 0)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('pk3')
    raise SystemExit(check(parser.parse_args().pk3))
