"""Face pitch of a model posed by a GLA, from the mesh: the front profile of the lower face (chin to nose) seen from
the side, against Kyle's at the same frame. + = the face tips down (chin in) more than Kyle's.

python tools/w3chars/head_pitch.py <frame> <pk3> <model> <gla> [<pk3> <model> <gla> ...]

The head is the vertices weighted mostly to cranium/face/jaw/eyes/lips; the lower face is its band from the chin up
to 45% of the head's height (below the eyes and fringe: hair over the forehead stays out). In each 1/12 height slice
the most forward vertex (the model faces -Y) is a profile point; the profile's lean from vertical is the pitch.
"""
import os
import sys
import zipfile
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'cloth', 'pipeline', 'model'))
sys.path.insert(0, os.path.join(HERE, '..', 'cloth', 'pipeline', 'skeleton'))
import jka      # noqa: E402
import jkagla   # noqa: E402

HEADB = ('cranium', 'face', 'jaw', 'leye', 'reye', 'ceyebrow', 'lblip2', 'rblip2', 'ltlip2', 'rtlip2')


def pitch(pk3, model, gla, frame, tmp):
    z = zipfile.ZipFile(pk3)
    gn = next(n for n in z.namelist() if n.lower() == 'models/players/%s/model.glm' % model.lower())
    p = os.path.join(tmp, model + '.glm')
    open(p, 'wb').write(z.read(gn))
    m = jka.read_glm(p)
    g = jkagla.read(gla)
    names = [b['name'] for b in g['bones']]
    par = [b['parent'] for b in g['bones']]
    D = jkagla.decode_pool(g['pool'])
    A = np.tile(np.eye(4), (len(par), 1, 1))
    A[:, :3] = D[g['idx'][frame]]
    F = A.copy()
    for i, q in enumerate(par):
        if q >= 0:
            F[i] = F[q] @ A[i]
    hb = {names.index(n) for n in HEADB if n in names}
    pts = []
    for s, sd in zip(m['lods'][0], m['surfaces']):
        if sd['name'].startswith('*') or sd['flags'] or '_cap_' in sd['name'].lower():
            continue
        for v in s['verts']:
            bi = [s['brefs'][b] for b in v['b']]
            if sum(w for b, w in zip(bi, v['w']) if b in hb) < 0.9:
                continue
            P = sum(w * (F[b, :3, :3] @ np.array(v['co']) + F[b, :3, 3]) for b, w in zip(bi, v['w']))
            pts.append(P)
    P = np.array(pts)
    # the body's facing: -Y in the rest; use the frame's pelvis heading to stay in the sagittal plane
    pel = F[names.index('pelvis')]
    fwd = -pel[:3, 1] if False else np.array([0.0, -1.0, 0.0])
    lo, hi = P[:, 2].min(), P[:, 2].max()
    band = P[P[:, 2] < lo + 0.45 * (hi - lo)]
    prof = []
    edges = np.linspace(band[:, 2].min(), band[:, 2].max(), 13)
    for a, b in zip(edges[:-1], edges[1:]):
        sl = band[(band[:, 2] >= a) & (band[:, 2] < b)]
        if len(sl):
            k = np.argmax(sl @ fwd)
            prof.append((sl[k] @ fwd, sl[k][2]))
    prof = np.array(prof)
    # lean: forward offset per unit height (a profile leaning back at the chin = face tipped down)
    k = np.polyfit(prof[:, 1], prof[:, 0], 1)[0]
    return float(np.degrees(np.arctan(k))), len(P)


def main():
    frame = int(sys.argv[1])
    rest = sys.argv[2:]
    tmp = tempfile.mkdtemp(prefix='head_pitch_')
    for i in range(0, len(rest), 3):
        a, n = pitch(rest[i], rest[i + 1], rest[i + 2], frame, tmp)
        print('%-30s %6.1f deg  (%d head verts)' % (rest[i + 1], a, n), flush=True)


if __name__ == '__main__':
    main()
