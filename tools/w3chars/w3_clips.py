"""W3 job clips (w3_export.py --no-bake --anims) -> appended to a townsfolk model's own GLA, played by raw frames.

python -I tools/w3chars/w3_clips.py <export dir> <fit dir> <clips dir>[,<clips dir>...] <model gla> <out dir> [--max-err 3.0]
    [--keep <clips.frames>] [--want <json>] [--pack <out.pk3> --model <name>]

<export dir>: the look's w3_export.py output (mesh.npz, mesh.json: bind matrices and weights). <fit dir>: a build_w3.py
output for that look (rest_fit.npz, bone_mapping.json). <clips dir>: w3_export.py --no-bake --anims run on the same
entity and appearance (anims.npz / anims.json; its mesh.json must carry the same bind); several (one per animation set)
separated by commas. <model gla>: the model's own GLA
(make_gla_np.py), whose frames stay as they are so animation.cfg still plays the stock rows. --keep: the GLA already
carries clips (an installed clips pack's GLA and its clips.frames): those rows keep their frames, clips of the same name
are not added again, and the new clips follow them. --want: {clip: animation set} (a clip in several clip dirs is
taken from that set's export only; clips not listed are left out).

Method: no retargeting. Each humanoid bone follows the W3 bone that carries most of its skin weight. A vertex of the
GLM sits at FIT = T_w POS (build_w3's rest fit T_w of that W3 bone, POS the W3 bind position in game units), and W3
moves it to C G_w(f) G_w(bind)^-1 C^-1 POS (C: turn 180 about Z, 37.5 u/m). So the bone's skin matrix is
F(f) = C G_w(f) G_w(bind)^-1 C^-1 T_w^-1; pool entries A = F_parent^-1 F. Humanoid bones with no weights (tags, Motion)
follow their parent. The W3 bone with no track in the clip (face rig, dangles) moves with its nearest animated ancestor.

Writes <out>/<gla file name> (the own GLA with the clips after its stock frames), <out>/clips.frames (clip, first,
end (exclusive), frames, loops, seconds; a W3 name's characters outside [A-Za-z0-9_] become _: director "frames <first> <end>" and misc_model_ghoul2 "frames" play at
20 fps), <out>/clips_report.json with the per-clip vertex error of the decoded GLA against W3's own skinning of the
same vertices (all W3 weights, game units), the lowest vertex per sampled frame of both (ground: W3's floor under the clip is 0, the model's
origin; GLA minus W3 is what the conversion adds), the seam (largest vertex step from the clip's last frame back to its first) and the Trajectory
bone's travel; <out>/clips_poses.npz the first and last pose of every clip on a vertex subset (transition checks
between the clips of a job). The error comes from bones merged onto one humanoid bone (finger tips,
roll bones split over two: knees in a deep bend), from vertices
weighted across two bones whose rest fits differ (a hem between the legs: the fit straightens each leg its own way, so
the blend cannot be exact; about 3 u) and from the 4-weight cap. Exits 1 if any clip's 99th percentile error passes --max-err.
--pack writes an override pack (the new GLA at models/players/_humanoid/<gla file>, the table at
models/players/<model>/clips.frames) to load after the model's own pack: the clips stay apart until the owner has
reviewed every row.
"""
import sys, os, re, json, collections, math
from pathlib import Path
import numpy as np
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[0] / 'cloth' / 'pipeline' / 'skeleton'))
import jkagla

args = sys.argv[1:]
def opt(n, d=None):
    if n in args:
        i = args.index(n); v = args[i + 1]; del args[i:i + 2]; return v
    return d
MAXERR = float(opt('--max-err', 3.0)); PACK = opt('--pack'); PMODEL = opt('--model'); KEEP = opt('--keep'); WANT = opt('--want')
EXP, FITD, CLIPDS, GLA_IN, OUT = args[:5]
CLIPDS = CLIPDS.split(',')
if WANT: WANT = json.load(open(WANT))
def tname(n): return re.sub(r'[^A-Za-z0-9_]+', '_', n).strip('_')
os.makedirs(OUT, exist_ok=True)
S = 37.5; TURN = np.diag([-1.0, -1.0, 1.0])
CS = np.eye(4); CS[:3, :3] = S * TURN; CSi = np.linalg.inv(CS)

meta = json.load(open(os.path.join(EXP, 'mesh.json'))); z = np.load(os.path.join(EXP, 'mesh.npz'))
SRC = [(d, json.load(open(os.path.join(d, 'anims.json')))) for d in CLIPDS]
an = SRC[0][1]
for d, a in SRC:
    if a['bones'] != an['bones']: raise SystemExit('%s: another main armature' % d)
rf = np.load(os.path.join(FITD, 'rest_fit.npz')); W3N = [str(n) for n in rf['names']]; TM = rf['T']
WI = {n: i for i, n in enumerate(W3N)}
mapping = {r['w3']: [(h['bone'], h['fraction']) for h in r['humanoid']] for r in json.load(open(os.path.join(FITD, 'bone_mapping.json')))}
G0 = {n: np.array(b['matrix']) for n, b in meta['bones'].items()}
W3PAR = {n: b['parent'] for n, b in meta['bones'].items()}
ANI = {n: i for i, n in enumerate(an['bones'])}
for CLIPD, _ in SRC:
    cmeta = json.load(open(os.path.join(CLIPD, 'mesh.json')))
    for n in an['bones']:   # the clip export must share the look export's bind
        if n in G0 and n in cmeta['bones']:
            d = np.abs(np.array(cmeta['bones'][n]['matrix']) - G0[n]).max()
            if d > 1e-4: raise SystemExit('%s: bind differs at %s (%.2g): clips were exported on another look' % (CLIPD, n, d))

def mover(n):   # nearest animated ancestor-or-self
    while n and n not in ANI: n = W3PAR.get(n)
    return n
g = jkagla.read(GLA_IN)
HN = [b['name'] for b in g['bones']]; HPAR = [b['parent'] for b in g['bones']]; nbh = len(HN); NFR0 = g['numFrames']
kept = []   # rows the input GLA already carries
if KEEP:
    kept = [l.rstrip('\n') for l in open(KEEP) if l.strip() and not l.startswith('//')]
    if int(kept[-1].split()[2]) != NFR0: raise SystemExit('--keep table ends at %s, the GLA has %d frames' % (kept[-1].split()[2], NFR0))

# ------------------------------------------------------------------ which W3 bone drives each humanoid bone
GN = meta['groups']
wr, wc, wv = z['wr'], z['wc'], z['wv'].astype(float)
gw3 = np.array([WI.get(n, -1) for n in GN]); ok = gw3[wc] >= 0
wr, wb, wv = wr[ok], gw3[wc[ok]], wv[ok]
nvert = len(z['pos'])
tot = np.bincount(wr, weights=wv, minlength=nvert); unweighted = tot == 0; tot[unweighted] = 1; wv = wv / tot[wr]
acc = collections.defaultdict(float)
for b, w in zip(wb, wv):
    for h, f in mapping[W3N[b]]: acc[(h, W3N[b])] += w * f
rules = {r['w3']: r['rule'] for r in json.load(open(os.path.join(FITD, 'bone_mapping.json')))}
def depth(n):
    d = 0
    while n in W3PAR and W3PAR[n]: n = W3PAR[n]; d += 1
    return d
driver = {}
# the W3 bone build_w3 mapped onto it ('core'; of several, the one nearest the root: thumb2 before thumb3), else the
# W3 bone carrying most of its weight (roll bones on the twist bones)
for (h, n), w in sorted(acc.items(), key=lambda x: (rules.get(x[0][1]) != 'core', depth(x[0][1]), -x[1])):
    if h not in driver and mover(n) and (rules.get(n) == 'core' or not any(k[0] == h and rules.get(k[1]) == 'core' for k in acc)):
        driver[h] = n
DRIVEN = sorted({ANI[mover(n)] for n in driver.values()})
missing = [h for h in HN if h not in driver]

def skin_frames(Gc):   # Gc: (n, nb_anim, 4, 4) W3 world matrices -> (n, nbh, 4, 4) humanoid skin matrices
    n = len(Gc); F = np.tile(np.eye(4), (n, nbh, 1, 1))
    for i, h in enumerate(HN):
        if h in driver:
            w = driver[h]; a = mover(w)
            M = Gc[:, ANI[a]] @ np.linalg.inv(G0[a])
            F[:, i] = CS @ M @ CSi @ np.linalg.inv(TM[WI[w]])
        elif HPAR[i] >= 0:
            F[:, i] = F[:, HPAR[i]]
    return F

# ------------------------------------------------------------------ clips -> pool
clips = []; enc_all = []; Fs = []; seen = {l.split()[0] for l in kept}
def samples(n): return sorted(set(range(0, n, max(1, n // 12))))
def ground_samples(n): return sorted(set(range(0, n, 4)) | {n - 1})
for CLIPD, an_ in SRC:
  AN = np.load(os.path.join(CLIPD, 'anims.npz'))
  for c in an_['clips']:
    if tname(c['name']) in seen: continue
    if WANT and WANT.get(tname(c['name'])) != an_['set'].replace(chr(92), '/'): continue
    seen.add(tname(c['name']))
    Gc = AN[c['name']].copy()
    if 'Trajectory' in ANI and 'Trajectory' in G0:
        # a job clip may stand the body away from the clip's origin (the trader 1.08 m behind it, behind his stall);
        # W3 moves the entity with the Trajectory bone. Shift the clip (ground plane) so its Trajectory starts where
        # the bind's does: the body stands on the model's origin; turns and steps within the clip stay
        off = Gc[0, ANI['Trajectory'], :2, 3] - G0['Trajectory'][:2, 3]
        Gc[:, :, :2, 3] -= off
        c['root_shift_m'] = [round(float(x), 3) for x in off]
    d = Gc[0][DRIVEN] - Gc[-1][DRIVEN]   # closes on the bones that move the mesh (W3 IK helpers need not)
    loops = bool(np.abs(d[:, :3, :3]).max() < 0.01 and np.abs(d[:, :3, 3]).max() < 0.005) and len(Gc) > 2
    Gend = Gc[-1].copy()   # the source's last frame
    if loops: Gc = Gc[:-1]
    traj = None
    if 'Trajectory' in ANI:
        T0, T1 = Gc[0, ANI['Trajectory']], Gend[ANI['Trajectory']]
        yaw = math.degrees(math.atan2(T1[1, 0], T1[0, 0]) - math.atan2(T0[1, 0], T0[0, 0]))
        traj = [round(float(x), 3) for x in (T1[:3, 3] - T0[:3, 3])] + [round((yaw + 180) % 360 - 180, 1)]
    F = skin_frames(Gc)
    A = F.copy()
    for i, p in enumerate(HPAR):
        if p >= 0: A[:, i] = np.linalg.inv(F[:, p]) @ F[:, i]
    enc_all.append(jkagla.encode(A[:, :, :3, :].reshape(-1, 3, 4)).reshape(len(F), nbh, 7))
    first = NFR0 + sum(x['frames'] for x in clips)
    clips.append(dict(name=tname(c['name']), w3_name=c['name'], source=an_['set'], traj_travel_m_deg=traj, first=first, end=first + len(F), frames=len(F), loops=loops,
                      seconds=round(len(F) / 20.0, 3), source_seconds=c['duration'], root_shift_m=c.get('root_shift_m')))
    ks = sorted(set(samples(len(Gc))) | set(ground_samples(len(Gc))))
    Fs.append((ks, Gc[ks]))
new = np.concatenate(enc_all)
pool_all = np.concatenate([g['pool'], new.reshape(-1, 7)])
pool, inv = np.unique(pool_all, axis=0, return_inverse=True)
old_idx = inv[g['idx'].reshape(-1)].reshape(g['idx'].shape)
new_idx = inv[len(g['pool']):].reshape(len(new), nbh)
idx = np.concatenate([old_idx, new_idx]).astype(np.int64)
name = os.path.basename(GLA_IN)
jkagla.write(os.path.join(OUT, name), g['name'], g['scale'], g['bones'], idx, pool)
with open(os.path.join(OUT, 'clips.frames'), 'w') as f:
    f.write('// clip  first  end(exclusive)  frames  loops  seconds   (20 fps; director: frames <first> <end>)\n')
    for l in kept: f.write(l + '\n')
    for c in clips: f.write('%-62s %6d %6d %5d %d %7.2f\n' % (c['name'], c['first'], c['end'], c['frames'], c['loops'], c['seconds']))

# ------------------------------------------------------------------ check: decoded GLA vs W3's own skinning
g2 = jkagla.read(os.path.join(OUT, name)); D = jkagla.decode_pool(g2['pool'])
assert (D[g2['idx'][:NFR0]] == jkagla.decode_pool(g['pool'])[g['idx']]).all(), 'stock frames changed'
POS = (z['pos'] @ TURN.T) * S; P4 = np.c_[POS, np.ones(nvert)]
def lbs(Mw, rows, bones, weights):
    p = np.einsum('kij,kj->ki', Mw[bones][:, :3], P4[rows]); out = np.zeros((nvert, 3)); np.add.at(out, rows, p * weights[:, None]); return out
fitM = TM
FIT = lbs(fitM, wr, wb, wv); FIT4 = np.c_[FIT, np.ones(nvert)]
hw = collections.defaultdict(lambda: collections.defaultdict(float))   # merged humanoid weights (top 4, as the GLM)
for r, b, w in zip(wr, wb, wv):
    for h, f in mapping[W3N[b]]: hw[int(r)][h] += float(w) * f
HI = {h: i for i, h in enumerate(HN)}
hr, hb, hv = [], [], []
for r, d in hw.items():
    it = sorted(d.items(), key=lambda x: -x[1])[:4]; it = [(a, w) for a, w in it if w > 0.01] or it[:1]; s = sum(w for _, w in it)
    for a, w in it: hr.append(r); hb.append(HI[a]); hv.append(w / s)
hr, hb, hv = np.array(hr), np.array(hb), np.array(hv)
used = np.zeros(nvert, bool); used[z['tv'].ravel()] = True; used &= ~unweighted
best = np.full(nvert, -1.0); dom = np.zeros(nvert, int)
for r, b, w in zip(wr, wb, wv):
    if w > best[r]: best[r] = w; dom[r] = b
dom_u = dom[used]
iG0 = {n: np.linalg.inv(G0[n]) for n in G0}
MV = [mover(n) for n in W3N]
def w3_pose(G):   # W3's own skinning of every vertex, game units
    Mw = np.array([CS @ G[ANI[m]] @ iG0[m] @ CSi if m else np.eye(4) for m in MV])
    return lbs(Mw, wr, wb, wv)
def gla_pose(fr):   # the decoded GLA frame on the fitted mesh
    A = np.eye(4)[None].repeat(nbh, 0); A[:, :3] = D[g2['idx'][fr]]
    F = A.copy()
    for i, p in enumerate(HPAR):
        if p >= 0: F[i] = F[p] @ A[i]
    p = np.einsum('kij,kj->ki', F[hb][:, :3], FIT4[hr]); got = np.zeros((nvert, 3)); np.add.at(got, hr, p * hv[:, None])
    return got
FIT0 = float(FIT[used, 2].min())
UV = np.flatnonzero(used); SUB = UV[::max(1, len(UV) // 3000)]
poses = {}
report = []
for c, (ks, Gs) in zip(clips, Fs):
    errs = []; gz = []; rz = []; dz = []; es = set(samples(c['frames']))
    for k, G in zip(ks, Gs):
        got = gla_pose(c['first'] + k)
        gz.append(got[used, 2].min())
        if k in es:
            ref = w3_pose(G); rz.append(ref[used, 2].min()); dz.append(gz[-1] - rz[-1])
            errs.append(np.linalg.norm(got - ref, axis=1)[used])
        if k == 0: p0 = got
        if k == c['frames'] - 1: p1 = got
    e = np.concatenate(errs)
    eb = np.mean([x for x in errs], axis=0)   # per vertex, by its heaviest W3 bone
    c['worst_w3_bones'] = sorted(((W3N[b], round(float(eb[dom_u == b].max()), 2)) for b in set(dom_u.tolist())), key=lambda x: -x[1])[:5]
    c.update(err_p50=round(float(np.percentile(e, 50)), 3), err_p99=round(float(np.percentile(e, 99)), 3), err_max=round(float(e.max()), 2))
    # ground: the lowest vertex, game units; 0 is W3's floor under the clip (the model's origin), GLA every 4th frame and
    # W3 on the error samples; ground_dz: GLA minus W3 on the same frames (what the conversion adds: float > 0, sink < 0)
    c.update(ground_min=round(float(min(gz)), 2), ground_max=round(float(max(gz)), 2),
             w3_ground_min=round(float(min(rz)), 2), w3_ground_max=round(float(max(rz)), 2),
             ground_dz_min=round(float(min(dz)), 2), ground_dz_max=round(float(max(dz)), 2))
    # seam: last frame back to the first (a looping clip's dropped duplicate frame is the first one, so this is one step)
    c['seam_u'] = round(float(np.linalg.norm(p1[used] - p0[used], axis=1).max()), 2)
    poses[c['name'] + '|0'] = p0[SUB].astype(np.float32); poses[c['name'] + '|1'] = p1[SUB].astype(np.float32)
    report.append(c)
    print('%-58s %4d fr  loop %d  err p50 %.3f p99 %.3f max %.2f u  ground %.2f..%.2f (w3 %.2f..%.2f, dz %.2f..%.2f)  seam %.2f' % (
        c['name'], c['frames'], c['loops'], c['err_p50'], c['err_p99'], c['err_max'], c['ground_min'], c['ground_max'],
        c['w3_ground_min'], c['w3_ground_max'], c['ground_dz_min'], c['ground_dz_max'], c['seam_u']), flush=True)
for l in kept:   # poses of the kept rows too, for transitions into and out of them
    n, f0, f1 = l.split()[:3]; f0, f1 = int(f0), int(f1)
    poses[n + '|0'] = gla_pose(f0)[SUB].astype(np.float32); poses[n + '|1'] = gla_pose(f1 - 1)[SUB].astype(np.float32)
np.savez_compressed(os.path.join(OUT, 'clips_poses.npz'), vertices=SUB, **poses)
json.dump(dict(gla=os.path.join(OUT, name), input_frames=NFR0, kept=kept, rest_fit_lowest=round(FIT0, 2), frames=len(idx), pool=len(pool), drivers=driver,
               undriven=missing, clips=report), open(os.path.join(OUT, 'clips_report.json'), 'w'), indent=1)
if PACK:
    import zipfile
    with zipfile.ZipFile(PACK, 'w', zipfile.ZIP_DEFLATED) as zf:
        zf.write(os.path.join(OUT, name), 'models/players/_humanoid/' + name)
        zf.write(os.path.join(OUT, 'clips.frames'), 'models/players/%s/clips.frames' % PMODEL)
    print('%s: %.1f MB' % (PACK, os.path.getsize(PACK) / 1e6))
if WANT:
    lost = sorted(set(WANT) - {c['name'] for c in clips} - {l.split()[0] for l in kept})
    if lost: print('WANTED BUT NOT IN ANY CLIP DIR: %s' % lost)
bad = [c['name'] for c in report if c['err_p99'] > MAXERR]
if bad: print('FAIL p99 error over %.1f u: %s' % (MAXERR, bad)); sys.exit(1)
