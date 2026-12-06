"""hc_motion_check.py -- run a hair-chains asset (HCH1) through the engine's own solver (hc_eval, the game's C) on
scripted motion, with the game's feel and flow defaults, and report how far the hair moves from its animated pose.

    python tools/hair/hc_motion_check.py model.chains --dll hc_eval.dll [--json out.json]

Scenarios (the asset's dt per step, after the engine's 12-step pre-roll on the start pose):
  rest   standing still 3 s: the settle offset is what the hair sags or lifts against its authored shape
  run    0 -> 300 u/s forward in 0.3 s, 1 s of running, a hard stop, 1 s still
  turn   180 deg yaw turns in 0.25 s, back and forth, 2.5 s
  jump   a 270 u/s jump under JKA gravity (800 u/s^2), landing, 1 s still
  nod    the host bone pitching +-25 deg at 1.5 Hz for 2 s, then still (the animation moving the head)
The entity's motion goes in through the reference frame (as the game feeds it); the nod moves the host bone's frame,
the particle targets and anchors with it, and the colliders on the host game bone. Chains hosted on other game bones
(garments) stay put in the nod: no scenario moves a limb, so leg poke-through is an in-game check.

Per scenario and particle group: offset from the animated position (cm; median and max over particles and steps),
the largest segment stretch (solved length / rest length) and any non-finite position.
"""
import argparse
import json
import math
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import chainsio  # noqa: E402
from hc_eval import FEEL_GAME, FLOW_GAME, HcEval  # noqa: E402

PREROLL = 12


def colmajor(m):
    return np.asarray(m, float).T.ravel()


def rot(axis, ang):
    a = np.asarray(axis, float)
    a /= np.linalg.norm(a)
    K = np.array([[0, -a[2], a[1]], [a[2], 0, -a[0]], [-a[1], a[0], 0]])
    return np.eye(3) + math.sin(ang) * K + (1 - math.cos(ang)) * K @ K


def scenario(name, dt):
    """per step: entity world matrix (4x4) and host frame in model space (4x4)"""
    steps = []
    I = np.eye(4)
    if name == 'rest':
        n = int(3 / dt)
        return [(I, I)] * n
    if name == 'run':
        x, v = 0.0, 0.0
        for i in range(int(2.6 / dt)):
            t = i * dt
            if t < 0.3:
                v = 300 * t / 0.3
            elif t < 1.3:
                v = 300
            elif t < 1.4:
                v = max(0.0, 300 * (1.4 - t) / 0.1)
            else:
                v = 0
            x += v * dt
            m = np.eye(4)
            m[1, 3] = -x   # the model faces -y
            steps.append((m, I))
        return steps
    if name == 'turn':
        yaw = 0.0
        for i in range(int(2.5 / dt)):
            t = i * dt
            ph = t % 1.0
            target = math.pi if (t // 1.0) % 2 == 0 else 0.0
            if ph < 0.25:
                start = 0.0 if target else math.pi
                yaw = start + (target - start) * (ph / 0.25)
            else:
                yaw = target
            m = np.eye(4)
            m[:3, :3] = rot([0, 0, 1], yaw)
            steps.append((m, I))
        return steps
    if name == 'jump':
        z, vz = 0.0, 270.0
        for i in range(int(1.8 / dt)):
            if i * dt > 0.1:
                vz -= 800 * dt
                z = max(0.0, z + vz * dt)
                if z == 0.0:
                    vz = 0.0
            m = np.eye(4)
            m[2, 3] = z
            steps.append((m, I))
        return steps
    if name == 'nod':
        return [(I, None if i * dt < 2.0 else 0.0) for i in range(int(3 / dt))]
    raise SystemExit('unknown scenario ' + name)


def run(path, dll, names, pivot_drop_cm=10.0):
    blob = open(path, 'rb').read()
    a = chainsio.read_asset(path)
    ev = HcEval(dll)
    dt = a['dt']
    upc = a['units_per_cm']
    bind = [np.array(b[2]).reshape(4, 4).T for b in a['bones']]
    head = np.array([m[:3, 3] for m in bind])
    pb = np.array([p[0] for p in a['particles']])
    groups = np.array([p[1] & 0xff for p in a['particles']])
    cones = a['cones']
    anchor_bone = [c[2] for c in cones]
    reps = a['repulsors']
    host = a['host_bone_name']
    # bone hosts: a bone below a root hosted on a game bone (a garment) does not move with the host bone's nod
    bh = list(a.get('bone_hosts') or [-1] * len(a['bones']))
    for i, b in enumerate(a['bones']):
        if b[1] >= 0:
            bh[i] = bh[b[1]]
    on_host = np.array([h < 0 for h in bh])
    rep_bind = np.array([[r[4:7], r[7:10]] for r in reps]) if reps else np.zeros((0, 2, 3))
    rep_host = np.array([[a['game_bones'][r[1]] == host, a['game_bones'][r[2]] == host] for r in reps]) if reps else np.zeros((0, 2), bool)
    roots = [head[b] for b in anchor_bone if b >= 0 and on_host[b]] or [head[b] for b in anchor_bone if b >= 0]
    pivot = np.mean(roots, axis=0) - np.array([0, 0, pivot_drop_cm * upc])
    out = {}
    for name in names:
        sc = scenario(name, dt)
        sc = [sc[0]] * PREROLL + sc
        n = len(sc)
        ref = np.zeros((n, 16))
        H = np.zeros((n, 4, 4))
        for i, (m, h) in enumerate(sc):
            ref[i] = colmajor(m)
            if name == 'nod':
                t = (i - PREROLL) * dt
                ang = 0.0 if (h is not None or t < 0) else math.radians(25) * math.sin(2 * math.pi * 1.5 * t)
                R = np.eye(4)
                R[:3, :3] = rot([1, 0, 0], ang)
                T1, T2 = np.eye(4), np.eye(4)
                T1[:3, 3] = pivot
                T2[:3, 3] = -pivot
                H[i] = T1 @ R @ T2
            else:
                H[i] = np.eye(4)
        tg = np.einsum('sij,pj->spi', H[:, :3, :3], head[pb]) + H[:, None, :3, 3]
        tg[:, ~on_host[pb]] = head[pb][~on_host[pb]]
        an = np.full((n, len(cones), 3), np.nan)
        for c, b in enumerate(anchor_bone):
            if b >= 0 and not on_host[b]:
                an[:, c] = head[b]
            elif b >= 0:
                an[:, c] = np.einsum('sij,j->si', H[:, :3, :3], head[b]) + H[:, :3, 3]
        rp = np.zeros((n, len(reps), 2, 3))
        for r in range(len(reps)):
            for e in range(2):
                if rep_host[r, e]:
                    rp[:, r, e] = np.einsum('sij,j->si', H[:, :3, :3], rep_bind[r, e]) + H[:, :3, 3]
                else:
                    rp[:, r, e] = rep_bind[r, e]
        pos = ev.run(blob, ref, np.arange(n, dtype=np.int32), tg, an, rp, tg[0], tg[0], feel=FEEL_GAME, flow=FLOW_GAME,
                     honour_inverse=True)
        pos, tg2 = pos[PREROLL:], tg[PREROLL:]
        off = np.linalg.norm(pos - tg2, axis=2) / upc
        stretch = []
        for c in cones:
            child = pos[:, c[0]]
            par = pos[:, c[1]] if c[1] >= 0 else an[PREROLL:, cones.index(c)]
            stretch.append(np.linalg.norm(child - par, axis=1) / max(c[9], 1e-9))
        stretch = np.array(stretch)
        res = dict(finite=bool(np.isfinite(pos).all()), stretch_max=float(np.nanmax(stretch)),
                   end_offset_cm_median=float(np.median(off[-1])), end_offset_cm_max=float(off[-1].max()), groups={})
        for g in sorted(set(groups)):
            o = off[:, groups == g]
            res['groups'][int(g)] = dict(n=int((groups == g).sum()), median=float(np.median(o)), p95=float(np.quantile(o, 0.95)),
                                         max=float(o.max()))
        out[name] = res
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('asset')
    ap.add_argument('--dll', required=True)
    ap.add_argument('--scenarios', default='rest,run,turn,jump,nod')
    ap.add_argument('--json')
    a = ap.parse_args(argv)
    out = run(a.asset, a.dll, a.scenarios.split(','))
    for name, r in out.items():
        print('%-5s finite %s  stretch max %.3f  end offset median %.2f max %.2f cm' % (
            name, r['finite'], r['stretch_max'], r['end_offset_cm_median'], r['end_offset_cm_max']))
        for g, s in r['groups'].items():
            print('      group %2d n %3d  offset cm median %6.2f p95 %6.2f max %6.2f' % (g, s['n'], s['median'], s['p95'], s['max']))
    if a.json:
        json.dump(out, open(a.json, 'w'), indent=1)
    return out


if __name__ == '__main__':
    main()
