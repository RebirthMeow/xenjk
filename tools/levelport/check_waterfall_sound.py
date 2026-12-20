"""Check spatial audio and articulated wind bells in the two Moonrise packs."""
import argparse
import io
import re
import struct
import wave
import zipfile

import numpy as np


def check(bsp_pack, scene_pack):
    with zipfile.ZipFile(bsp_pack) as z:
        bsp = z.read('maps/rt_waterfall.bsp')
        start, length = struct.unpack_from('<II', bsp, 8)
        entities = [dict(re.findall(r'"([^"]+)"\s+"([^"]*)"', ent))
                    for ent in re.findall(r'{([^{}]*)}', bsp[start:start+length].decode('ascii'))]
    speakers = [e for e in entities if e.get('classname') == 'target_speaker']
    loops = {e['noise'] for e in speakers if e.get('spawnflags') == '1'}
    if len(speakers) != 8 or len(loops) != 8 or len({e['origin'] for e in speakers}) != 8:
        raise ValueError('Expected eight distinct spatial loops')
    with zipfile.ZipFile(scene_pack) as z:
        cues = z.read('maps/rt_waterfall.signals').decode('ascii').splitlines()[1:]
        records = z.read('maps/rt_waterfall.xdrf').decode('ascii').splitlines()
        sounds = loops | {line.split()[-1] for line in cues}
        if len(sounds) != 12:
            raise ValueError('Missing strike variants')
        for path in sorted(sounds):
            with wave.open(io.BytesIO(z.read(path))) as wav:
                if wav.getparams()[:3] != (1, 2, 22050):
                    raise ValueError(path+' is not mono 16-bit 22.05 kHz')
                pcm = np.frombuffer(wav.readframes(wav.getnframes()), '<i2').astype(float)/32768
                if pcm.std() < .001 or abs(pcm).max() >= .99:
                    raise ValueError(path+' is silent or clipped')
                if path in loops and abs(pcm[0]-pcm[-1]) > 5*np.diff(pcm).std():
                    raise ValueError('Loop discontinuity in '+path)
    hangers = {}
    for line in records:
        if line.startswith('course '):
            period, count, *keys = np.fromstring(line[7:], sep=' ')
        if line.startswith('ride '):
            x, y, height, part, *_ = np.fromstring(line[5:], sep=' ')
            if part == 5 and height > 20:
                hangers.setdefault((x, y), []).append((height, period, np.reshape(keys, (int(count), 6))))
    if len(hangers) != 2 or len(cues) != 12:
        raise ValueError('Incomplete chime program')
    for (x, y), parts in hangers.items():
        (z, period, rod), (bottom, duration, sail) = sorted(parts, reverse=True)
        if period != duration or abs(z-bottom-9.3) > .001 or np.any(rod[:, :5]):
            raise ValueError('Expected shared period and fixed bell pivot')
        angles = -rod[:, 5]
        expected = np.column_stack([9.3*np.sin(angles), np.zeros(len(rod)), 9.3*(1-np.cos(angles))])
        np.testing.assert_allclose(sail[:, :3], expected, atol=.001)
        if abs(np.diff(np.vstack([sail, sail[0]]), axis=0)).max() > .4:
            raise ValueError('Discontinuous sail motion')
        contact = abs(np.sin(angles))*5.75
        if contact.max() > 2.101:
            raise ValueError('Striker crosses the lip')
        frames = set()
        for line in cues:
            kind, cycle, when, sx, sy, sz, path = line.split()
            if (float(sx), float(sy)) != (x, y):
                continue
            if kind != 'cue' or int(cycle) != 1000*period or abs(float(sz)-z+5.75) > .001:
                raise ValueError('Misplaced cue '+line)
            frame = round(len(rod)*int(when)/int(cycle))
            if contact[frame] < 2.04 or frame in frames:
                raise ValueError('Strike away from rim or repeated '+line)
            frames.add(frame)
        if len(frames) != 6:
            raise ValueError('Missing strikes')
        print(f'{x:g} {y:g}  {period:g}s  {len(frames)} contacts, hinge and wrap checked')
    print(f'{len(loops)} spatial loops and {len(sounds)-len(loops)} bell samples checked')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('bsp')
    parser.add_argument('scene')
    args = parser.parse_args()
    check(args.bsp, args.scene)
