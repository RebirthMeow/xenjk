"""Packs a bspz encode directory into one BSPZ container (codemp/qcommon/bspz_codec.h has the layout).

    python -I pack.py <dir> <out.bspz> [level]

Frames: meta, rest, then each segment's streams, zstd at `level` (default 19). The float stream `dist` is
byte-transposed first (its bytes regrouped by position), as bspz_codec.h's streamTransposed says.
"""
import glob
import os
import struct
import sys

import numpy as np
import zstandard as zs

NAMES = ['code', 'negidx', 'nres_core', 'nres_edge', 'cidx', 'comp1', 'comp2', 'dist', 'dres_neg', 'dres_box',
         'dres_edge', 'dres_cor', 'coridx', 'sref', 'sshader', 'ssurf', 'bfirst', 'bnum', 'bshader', 'twin']
TRANSPOSED = {'dist'}
TAG_META, TAG_REST = 0xffff00, 0xffff01


def main():
    d, out = sys.argv[1], sys.argv[2]
    lvl = int(sys.argv[3]) if len(sys.argv) > 3 else 19
    jobs = [(TAG_META, os.path.join(d, 'meta.bin'), False), (TAG_REST, os.path.join(d, 'rest.bin'), False)]
    segs = sorted(glob.glob(os.path.join(d, 's[0-9][0-9]*')), key=lambda p: int(os.path.basename(p)[1:]))
    for sd in segs:
        k = int(os.path.basename(sd)[1:])
        for i, n in enumerate(NAMES):
            jobs.append((k << 8 | i, os.path.join(sd, n + '.bin'), n in TRANSPOSED))
    cz = zs.ZstdCompressor(level=lvl)
    heads, bodies, per = [], [], {}
    for tag, path, tr in jobs:
        with open(path, 'rb') as f:
            b = f.read()
        if tr and b and len(b) % 4 == 0:
            b = np.ascontiguousarray(np.frombuffer(b, np.uint8).reshape(-1, 4).T).tobytes()
        else:
            tr = False
        c = cz.compress(b) if b else b''
        heads.append(struct.pack('<IIIB', tag, len(b), len(c), 1 if tr else 0))
        bodies.append(c)
        n = 'meta' if tag == TAG_META else 'rest' if tag == TAG_REST else NAMES[tag & 0xff]
        per[n] = per.get(n, 0) + len(c)
    tmp = out + '.tmp'
    with open(tmp, 'wb') as f:
        f.write(b'BSPZ' + struct.pack('<II', 1, len(jobs)))
        f.writelines(heads)
        f.writelines(bodies)
    os.replace(tmp, out)
    for n, v in sorted(per.items(), key=lambda x: -x[1]):
        print(f'{n:10} {v / 1e6:8.2f} MB')
    print('total %.1f MB' % (os.path.getsize(out) / 1e6))


if __name__ == '__main__':
    main()
