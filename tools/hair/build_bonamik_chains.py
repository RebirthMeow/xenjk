"""build_bonamik_chains.py -- a hair-chains sidecar (HCH1 v2, docs/hair/FORMAT.md) for a converted Ghoul2 model from the
source game's own bone-dynamics asset (a Bonamik BNM, read from a JSON property dump), its skinned source glTF and the
converted GLM. The particles, cones, links and collision shapes are the authored ones ("Route A", docs/hair/README.md);
this tool only moves them into the GLM's bind space and lists which GLM vertices ride which simulated bones.

    python tools/hair/build_bonamik_chains.py char.json --glm model.glm --gla _humanoid.gla --out model.chains
        [--report report.json]

char.json (per character, kept beside the private source data, never in the repository):
  gltf                  the skinned source glTF/GLB the GLM was converted from (its skeleton carries the dynamics bones)
  dump, bnm             the property dump (JSON) and the BNM export's name in it
  host                  source bone the hair hangs from (default C_Head_a); the game bone is found by vertex vote
  groups                BNM body groups to simulate (default: every group whose chains all hang from the host)
  body_groups           garment groups to simulate as well (trousers, belts, skirts, bows): each chain root hangs
                        from the nearest ancestor bone that is no dynamics helper and rides that bone's game bone
                        (the bone-host table); its particles are body physics (r_hairSprings*). The palette holds 256
                        bones, so list them in priority order and drop from the end until the build fits
  body_group            the r_hairSpring* group of garment particles: 0 the rest (default), 1 chest, 2 hips
  helper_marks          name parts of dynamics helper bones a garment host is never (default _Phy _Spo Kdi _End)
  exclude_groups        groups to leave rigid
  mirrors               {target bone: driver bone}: the target copies the driver's solved local rotation delta (the
                        source drives such bones by a kinematic graph, not by the BNM)
  collision_iterations  override the BNM's count
  dedupe_shapes         drop repeated shapes (same type and bodies), default true
  offset_axes           how a BNM body offset (source bone-local, cm) maps onto the glTF bone's local axes: three signed
                        axis names, default ["x", "z", "-y"] (an Unreal offset (x, y, z) is glTF (x, z, -y))
  up                    the GLM's up axis (default [0, 0, 1]); gravity points the other way

How the spaces meet. The converter re-poses each body region of the source mesh onto the target skeleton, so there is
no single source-to-GLM transform. Vertices are paired by texture coordinate (only coordinates that occur once on both
sides), and a similarity transform (scale, rotation, translation) is fitted per source bone to the pairs that bone
dominates. The host bone's fit places the hair bones and each garment host's fit its own chains (bind matrices keep
the rotation only: the engine requires rigid binds); each collision shape uses its own bone's fit and rides the game
bone most of those pairs are skinned to. A shape whose bone has no skinned bone above it (a kinematic-graph helper) is
dropped.

Rules carried from earlier conversions:
  - a dynamic body that is no cone's child (a "coneless root") is pinned to its bone: the engine only moves bones
    through cones, and a free particle with no cone flings;
  - BNM rigid-follow records (mKDIs) cannot be expressed (anchors are animated, not simulated): reported, not ported;
    so are links from a particle to a kinematic body (HCH1 links join particles);
  - plane shapes are skipped (as the Route-A solver does); containment (bIsInverse) shapes get the containment flag;
  - a particle in no usable receiver shape keeps the point test as a sphere receiver of its own radius.
"""
import argparse
import collections
import json
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import chainsio  # noqa: E402

PALETTE = 256


# ---------------------------------------------------------------------------------------------- source glTF
def _quat_mat(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def _node_local(n):
    if 'matrix' in n:
        return np.array(n['matrix'], float).reshape(4, 4).T
    m = np.eye(4)
    if 'rotation' in n:
        m[:3, :3] = _quat_mat(n['rotation'])
    if 'scale' in n:
        m[:3, :3] = m[:3, :3] * np.array(n['scale'], float)[None, :]
    if 'translation' in n:
        m[:3, 3] = n['translation']
    return m


def load_gltf(path):
    """the skeleton's bind world matrices and every skinned vertex at bind: position, uv, bone weights"""
    raw = open(path, 'rb').read()
    if raw[:4] == b'glTF':
        n = struct.unpack_from('<I', raw, 12)[0]
        g = json.loads(raw[20:20 + n])
        bufs = [raw[20 + n + 8:]]
    else:
        g = json.loads(raw)
        d = os.path.dirname(path)
        bufs = [open(os.path.join(d, b['uri']), 'rb').read() for b in g['buffers']]
    ct = {5126: np.float32, 5125: np.uint32, 5123: np.uint16, 5121: np.uint8}
    nc = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}

    def acc(i):
        a = g['accessors'][i]
        bv = g['bufferViews'][a['bufferView']]
        k, dt = nc[a['type']], np.dtype(ct[a['componentType']])
        off = bv.get('byteOffset', 0) + a.get('byteOffset', 0)
        st = bv.get('byteStride', k * dt.itemsize)
        b = np.frombuffer(bufs[bv.get('buffer', 0)], np.uint8, count=st * (a['count'] - 1) + k * dt.itemsize, offset=off)
        out = np.lib.stride_tricks.as_strided(b, (a['count'], k * dt.itemsize), (st, 1)).copy().view(dt).reshape(a['count'], k)
        if a.get('normalized') and dt != np.float32:
            out = out.astype(float) / np.iinfo(dt).max
        return out

    parent = {}
    for i, nd in enumerate(g['nodes']):
        for c in nd.get('children', []):
            parent[c] = i
    world = {}

    def wm(i):
        if i not in world:
            world[i] = (wm(parent[i]) if i in parent else np.eye(4)) @ _node_local(g['nodes'][i])
        return world[i]

    names, bone_world, bone_parent = [], {}, {}
    for sk in g.get('skins', []):
        for j in sk['joints']:
            nm = g['nodes'][j]['name']
            if nm not in bone_world:
                names.append(nm)
                bone_world[nm] = wm(j)
    jnodes = {g['nodes'][j]['name']: j for sk in g.get('skins', []) for j in sk['joints']}
    for nm, j in jnodes.items():
        p = parent.get(j)
        while p is not None and g['nodes'][p].get('name') not in jnodes:
            p = parent.get(p)
        bone_parent[nm] = None if p is None else g['nodes'][p]['name']
    bidx = {n: i for i, n in enumerate(names)}

    P, UV, BI, BW = [], [], [], []
    for ni, nd in enumerate(g['nodes']):
        if 'mesh' not in nd or 'skin' not in nd:
            continue
        sk = g['skins'][nd['skin']]
        ibm = acc(sk['inverseBindMatrices']).reshape(-1, 4, 4).transpose(0, 2, 1) if 'inverseBindMatrices' in sk \
            else np.tile(np.eye(4), (len(sk['joints']), 1, 1))
        skm = np.array([wm(j) @ ibm[k] for k, j in enumerate(sk['joints'])])
        jmap = np.array([bidx[g['nodes'][j]['name']] for j in sk['joints']])
        for pr in g['meshes'][nd['mesh']]['primitives']:
            at = pr['attributes']
            v = acc(at['POSITION']).astype(float)
            j = acc(at['JOINTS_0']).astype(int)
            w = acc(at['WEIGHTS_0']).astype(float)
            if 'JOINTS_1' in at:
                j = np.hstack([j, acc(at['JOINTS_1']).astype(int)])
                w = np.hstack([w, acc(at['WEIGHTS_1']).astype(float)])
            w = w / np.maximum(w.sum(1, keepdims=True), 1e-12)
            m = np.einsum('vk,vkij->vij', w, skm[j])
            P.append(np.einsum('vij,vj->vi', m, np.c_[v, np.ones(len(v))])[:, :3])
            UV.append(acc(at['TEXCOORD_0']).astype(np.float32))
            BI.append(jmap[j])
            BW.append(w)
    width = max(b.shape[1] for b in BI)
    BI = np.vstack([np.pad(b, ((0, 0), (0, width - b.shape[1]))) for b in BI])
    BW = np.vstack([np.pad(b, ((0, 0), (0, width - b.shape[1]))) for b in BW])
    return dict(names=names, index=bidx, world=bone_world, parent=bone_parent, P=np.vstack(P), UV=np.vstack(UV),
                BI=BI, BW=BW)


# ---------------------------------------------------------------------------------------------- the GLM
def load_glm(glm_path, gla_path):
    sys.path.insert(0, os.path.join(HERE, '..', 'cloth', 'pipeline', 'model'))
    import jka
    gla = jka.read_gla(gla_path)
    glm = jka.read_glm(glm_path)
    gnames = [b['name'] for b in gla['bones']]
    lods = []
    for lod in glm['lods']:
        rows = []
        for si, (sf, d) in enumerate(zip(glm['surfaces'], lod)):
            if sf['name'].startswith('*') or not d['verts']:
                continue
            co = np.array([v['co'] for v in d['verts']], float)
            uv = np.array([v['uv'] for v in d['verts']], np.float32)
            dom = [gnames[d['brefs'][v['b'][int(np.argmax(v['w']))]]] for v in d['verts']]
            rows.append(dict(surf=si, name=sf['name'], co=co, uv=uv, dom=dom, count=len(d['verts'])))
        lods.append(rows)
    return dict(lods=lods, gla_names=gnames, num_bones=glm['numBones'])


# ---------------------------------------------------------------------------------------------- fits
def similarity(A, B):
    """least-squares s, R, t with B ~ s R A + t (Umeyama)"""
    ma, mb = A.mean(0), B.mean(0)
    a, b = A - ma, B - mb
    U, sv, Vt = np.linalg.svd(b.T @ a / len(A))
    D = np.eye(3)
    D[2, 2] = np.sign(np.linalg.det(U @ Vt))
    R = U @ D @ Vt
    s = float((sv * np.diag(D)).sum() / ((a ** 2).sum() / len(A)))
    return s, R, mb - s * R @ ma


def robust_similarity(A, B, keep=0.8, rounds=6):
    m = np.ones(len(A), bool)
    for _ in range(rounds):
        s, R, t = similarity(A[m], B[m])
        r = np.linalg.norm((s * (R @ A.T)).T + t - B, axis=1)
        m = r <= max(np.quantile(r, keep), 1e-7)
    return s, R, t, r


def uv_pairs(src, glm):
    """(src vertex, GLM LOD-0 row, index) for texture coordinates that occur exactly once on each side"""
    def keys(uv):
        return [tuple(k) for k in np.round(uv.astype(np.float64), 6)]
    gco, guv, gdom = [], [], []
    for r in glm['lods'][0]:
        gco.append(r['co'])
        guv.append(r['uv'])
        gdom += r['dom']
    gco, guv = np.vstack(gco), np.vstack(guv)
    gk = keys(guv)
    gcount = collections.Counter(gk)
    best = None
    for flip in (False, True):
        uv = src['UV'].copy()
        if flip:
            uv[:, 1] = 1 - uv[:, 1]
        sk = keys(uv)
        scount = collections.Counter(sk)
        first = {}
        for i, k in enumerate(sk):
            if scount[k] == 1:
                first[k] = i
        si, gi = [], []
        for j, k in enumerate(gk):
            if gcount[k] == 1 and k in first:
                si.append(first[k])
                gi.append(j)
        if best is None or len(si) > len(best[0]):
            best = (np.array(si), np.array(gi), flip)
    si, gi, flip = best
    return dict(src=si, glm_co=gco[gi], glm_dom=np.array(gdom)[gi], flip=flip, glm_all=gco)


def descendants(src, root):
    kids = collections.defaultdict(list)
    for b, p in src['parent'].items():
        if p is not None:
            kids[p].append(b)
    out, todo = set(), [root]
    while todo:
        b = todo.pop()
        out.add(b)
        todo += kids[b]
    return out


def fit_bones(src, pairs, bones, host, min_pairs=16, pool_tol_cm=2.0, strict=True):
    """per source bone: the similarity fit to its pairs and the game bone those pairs are skinned to. A bone's pairs
    are the ones it dominates (the host: its whole subtree, as face and hair are rigid with the skull at bind). With
    too few, the bone pools the pairs of the unfitted bones below it (twist and helper bones), if they still fit as
    one rigid piece; failing that it borrows its nearest fitted ancestor's fit and game bone."""
    fitset = set(bones) | {host}
    dom = src['BI'][pairs['src'], np.argmax(src['BW'][pairs['src']], axis=1)]
    memo = {}

    def owner(n):
        if n not in memo:
            b = n
            while b is not None and b not in fitset:
                b = src['parent'].get(b)
            memo[n] = b
        return memo[n]
    own = np.array([owner(src['names'][d]) or '' for d in dom])
    direct = np.array(src['names'])[dom]
    host_set = descendants(src, host)
    cache = {}

    def fit(b):
        if b not in cache:
            sel = np.isin(direct, list(host_set)) if b == host else direct == b
            pooled = False
            if sel.sum() < min_pairs:
                sel, pooled = own == b, True
            res = None
            if sel.sum() >= min_pairs:
                s, R, t, r = robust_similarity(src['P'][pairs['src'][sel]], pairs['glm_co'][sel])
                votes = collections.Counter(pairs['glm_dom'][sel])
                gb, n = votes.most_common(1)[0]
                res = dict(s=s, R=R, t=t, pairs=int(sel.sum()), residual_median=float(np.median(r)),
                           residual_p95=float(np.quantile(r, 0.95)), game_bone=gb, vote_share=n / sel.sum(),
                           pooled=pooled)
                if pooled and res['residual_p95'] > pool_tol_cm * s / 100.0:
                    res = None   # the helpers below it were posed on their own (fingers): not one rigid piece
            cache[b] = res
        return cache[b]

    fits = {}
    for b in bones:
        f, hop = fit(b), b
        while f is None and src['parent'].get(hop):
            hop = src['parent'][hop]
            f = fit(hop)
        if f is None:
            if not strict:
                continue
            raise SystemExit('no fit for bone %s or any ancestor' % b)
        f = dict(f)
        if hop != b:
            f['borrowed_from'] = hop
        fits[b] = f
    return fits


def apply_point(f, p):
    return f['s'] * (f['R'] @ p) + f['t']


def rigid_bind(f, m):
    """a source bone's world matrix in GLM bind space: rotation only (rigid), translation through the full fit"""
    U, _, Vt = np.linalg.svd(m[:3, :3])
    r = U @ Vt
    out = np.eye(4)
    out[:3, :3] = f['R'] @ r
    out[:3, 3] = apply_point(f, m[:3, 3])
    return out


# ---------------------------------------------------------------------------------------------- the BNM
def load_bnm(dump, name):
    d = json.load(open(dump, encoding='utf-8'))
    for a in d['assets']:
        for e in a['exports']:
            if e['name'] == name:
                return e['properties']['Properties']
    raise SystemExit('%s not in %s' % (name, dump))


AXES = {'x': 0, 'y': 1, 'z': 2}


def offset_matrix(spec):
    m = np.zeros((3, 3))
    for row, a in enumerate(spec):
        m[row, AXES[a[-1]]] = -1.0 if a.startswith('-') else 1.0
    return m


def body_frame(bnm_by, src, name, axes):
    """(source bone, glTF world matrix) of a body: its bone's frame moved by the body's offset (chained through
    parent bodies); offsets are source centimetres in source bone-local axes"""
    b = bnm_by[name]
    loc = np.eye(4)
    loc[:3, :3] = axes @ _quat_mat([b['m_LocalRotation'][k] for k in 'XYZW']) @ axes.T
    loc[:3, 3] = axes @ np.array([b['m_LocalTransform'][k] for k in 'XYZ'], float) * 0.01
    p = b['mParentName']
    if p in bnm_by:
        bone, m = body_frame(bnm_by, src, p, axes)
        return bone, m @ loc
    if p not in src['world']:
        return None, None
    return p, src['world'][p] @ loc


# ---------------------------------------------------------------------------------------------- build
def build(cfg, src, glm, log):
    bnm = load_bnm(cfg['dump'], cfg['bnm'])
    host = cfg.get('host', 'C_Head_a')
    axes = offset_matrix(cfg.get('offset_axes', ['x', 'z', '-y']))
    sm = bnm['mSceneManager']
    bodies = bnm['mBodies']
    by = {b['mName']: b for b in bodies}
    cones_src = bnm['mCones']
    cone_child = {c['mB'] for c in cones_src}
    host_set = descendants(src, host)

    # which groups: every chain root (a kinematic or pinned body's bone) under the host
    def root_bone(c):
        a = by.get(c['mA'])
        return a and a['mParentName']
    dyn = [b for b in bodies if not b.get('m_IsKinematic')]
    group_ok = collections.defaultdict(lambda: True)
    for b in dyn:
        group_ok[b['mGroupName']] &= b['mParentName'] in host_set
    for c in cones_src:
        if c['mB'] in by and not by[c['mB']].get('m_IsKinematic'):
            r = root_bone(c)
            if r is not None and by[c['mA']].get('m_IsKinematic'):
                group_ok[by[c['mB']]['mGroupName']] &= r in host_set
    if cfg.get('groups'):
        groups = list(cfg['groups'])
    else:
        groups = sorted(g for g, ok in group_ok.items() if ok)
    body_groups = [g for g in cfg.get('body_groups', []) if g not in groups]
    unknown = [g for g in body_groups if g not in group_ok]
    if unknown:
        raise SystemExit('body groups not in the BNM: %s' % unknown)
    groups = [g for g in groups + body_groups if g not in set(cfg.get('exclude_groups', []))]
    other = sorted(set(group_ok) - set(groups))
    log['groups'] = groups
    log['rigid_groups'] = other

    sel = [b for b in dyn if b['mGroupName'] in groups and b['mParentName'] in src['world']]
    missing = [b['mParentName'] for b in dyn if b['mGroupName'] in groups and b['mParentName'] not in src['world']]
    if missing:
        raise SystemExit('dynamic bodies on bones absent from the glTF: %s' % missing[:8])
    pinned = [b for b in sel if b['mName'] not in cone_child]
    log['pinned_coneless_roots'] = [b['mParentName'] for b in pinned]
    parts = [b for b in sel if b['mName'] in cone_child]
    pidx = {b['mName']: i for i, b in enumerate(parts)}
    off = [b['mParentName'] for b in parts if np.abs([b['m_LocalTransform'][k] for k in 'XYZ']).max() > 1e-4]
    if off:
        log['particle_offsets_ignored'] = off
    log['kdi_follows_not_ported'] = [dict(follower=by[k['mB']]['mParentName'], driver=by[k['mA']]['mParentName'],
                                          translation=k['mTranslationWeight'], rotation=k['mRotationWeight'])
                                     for k in bnm.get('mKDIs', [])
                                     if by.get(k['mB'], {}).get('mGroupName') in groups or by.get(k['mA'], {}).get('mGroupName') in groups]

    # cones (children are selected particles; parents a particle or a kinematic/pinned body's bone)
    cones = []
    for c in cones_src:
        if c['mB'] not in pidx:
            continue
        a = by.get(c['mA'])
        if a is None:
            raise SystemExit('cone parent %s is no body' % c['mA'])
        parent = pidx.get(c['mA'])
        anchor = None if parent is not None else a['mParentName']
        if anchor is not None and anchor not in src['world']:
            raise SystemExit('cone anchor %s not in the glTF' % anchor)
        cones.append(dict(child=pidx[c['mB']], parent=parent, anchor=anchor,
                          limit=np.radians(max(c['mLimitY'], c['mLimitZ'])), inner=c['mInnerConeStr'],
                          outer=c['mOuterConeStr'], stretch=c['mStretchedStrength'], compress=c['mCompressedStrength'],
                          parent_strength=c['mLinkParentStrength']))
    seen = collections.Counter(c['child'] for c in cones)
    if any(n > 1 for n in seen.values()):
        raise SystemExit('a particle is the child of more than one cone')
    parent_of = {c['child']: c['parent'] for c in cones}

    def depth(i):
        d = 0
        while parent_of.get(i) is not None:
            i = parent_of[i]
            d += 1
        return d
    cones.sort(key=lambda c: depth(c['child']))

    links = [dict(a=pidx[l['mA']], b=pidx[l['mB']], stretch=l['mStretchedStrength'], compress=l['mCompressedStrength'])
             for l in bnm.get('mLinks', []) if l['mA'] in pidx and l['mB'] in pidx]
    # a link from a particle to a kinematic body (a tether to the skull) has no HCH1 record: links join particles
    log['links_to_kinematic_not_ported'] = [dict(particle=by[x]['mParentName'], kinematic=by[y]['mParentName'],
                                                 stretch=l['mStretchedStrength'], compress=l['mCompressedStrength'])
                                            for l in bnm.get('mLinks', []) for x, y in ((l['mA'], l['mB']), (l['mB'], l['mA']))
                                            if x in pidx and y not in pidx]

    # shapes. A collider on a bone the source simulates or the hair moves cannot follow it (the engine's colliders ride
    # game bones): dropped.
    # A collider on any other bone below the host is rigid with the skull and rides the host.
    moving = {b['mParentName'] for b in dyn}   # bones the source simulates, here or in a group left rigid
    for b in {c['anchor'] for c in cones if c['anchor']} | {parts[c['parent']]['mParentName'] for c in cones if c['parent'] is not None}:
        moving |= descendants(src, b) - {b}
    kin = {b['mName'] for b in bodies if b.get('m_IsKinematic')}
    # a collider needs a fit: its bone or an ancestor must dominate skinned vertices (not a bare kinematic-graph helper)
    pairs_uv = uv_pairs(src, glm)
    pdom = collections.Counter(np.array(src['names'])[src['BI'][pairs_uv['src'], np.argmax(src['BW'][pairs_uv['src']], axis=1)]])

    def fittable(b):
        while b is not None:
            if b in host_set or pdom[b] >= 16:
                return True
            b = src['parent'][b]
        return False
    dropped_unfit = set()
    dropped_moving = 0
    receivers, repulsors, lookup, sigs = [], [], {}, set()
    dupes = 0
    for s in bnm.get('mShapes', []):
        names = s.get('mBodies') or []
        if s['mType'] not in ('sphere', 'capsule') or not names:
            continue
        sig = (s['mType'], tuple(names), tuple(s.get('mReceiverGroups', [])), tuple(s.get('mRepulsorGroups', [])),
               bool(s.get('bIsInverse')))
        if cfg.get('dedupe_shapes', True) and sig in sigs:
            dupes += 1
            continue
        sigs.add(sig)
        if all(n in kin for n in names) and s.get('mRepulsorGroups'):
            ents = []
            for n in names:
                bone, m = body_frame(by, src, n, axes)
                if bone is None or bone in moving or not fittable(bone):
                    dropped_moving += bone is not None and bone in moving
                    if bone is not None and bone not in moving:
                        dropped_unfit.add(bone)
                    ents = None
                    break
                ents.append(dict(bone=host if bone in host_set else bone, point=m[:3, 3], radius=by[n]['m_Radius']))
            if ents:
                lookup[s['mShapeId']] = ('rep', len(repulsors))
                repulsors.append(dict(entries=ents, groups=set(s['mRepulsorGroups']),
                                      inverse=bool(s.get('bIsInverse'))))
        elif s.get('mReceiverGroups'):
            ps = [pidx.get(n) for n in names]
            if any(p is None for p in ps):
                continue
            lookup[s['mShapeId']] = ('rcv', len(receivers))
            receivers.append(dict(particles=ps, groups=set(s['mReceiverGroups'])))
    log['duplicate_shapes_dropped'] = dupes
    log['colliders_on_moving_bones_dropped'] = dropped_moving
    log['colliders_without_fit_dropped'] = sorted(dropped_unfit)
    # particles in no receiver shape keep the point test with the groups of the shapes that list them
    pgroups = collections.defaultdict(set)
    for s in bnm.get('mShapes', []):
        for n in s.get('mBodies') or []:
            if n in pidx:
                pgroups[pidx[n]] |= set(s.get('mReceiverGroups', []))
    covered = {p for r in receivers for p in r['particles']}
    point_only = [i for i in range(len(parts)) if i not in covered and pgroups[i]]
    for i in point_only:
        receivers.append(dict(particles=[i], groups=pgroups[i], point=True))
    log['point_only'] = len(point_only)
    pairs = set()
    for ri, r in enumerate(receivers):
        for pj, p in enumerate(repulsors):
            if r['groups'] & p['groups']:
                pairs.add((ri, pj))
    cliques = 0
    for cq in bnm.get('mCollisionCliques', []):
        res = [lookup.get(i) for i in cq.get('mShapeIds', [])]
        if len(res) < 2 or None in res or {k for k, _ in res} != {'rcv', 'rep'}:
            continue
        pr = (next(i for k, i in res if k == 'rcv'), next(i for k, i in res if k == 'rep'))
        if pr not in pairs:
            pairs.add(pr)
            cliques += 1
    log['clique_pairs'] = cliques
    used = sorted({p for _, p in pairs})
    remap = {p: i for i, p in enumerate(used)}
    repulsors = [repulsors[p] for p in used]
    pairs = sorted((r, remap[p]) for r, p in pairs)

    # bones: particles, anchors, the paths between them, mirror targets and drivers, and weighted descendants
    part_bones = [b['mParentName'] for b in parts]
    anchors = sorted({c['anchor'] for c in cones if c['anchor']})
    mirrors = cfg.get('mirrors', {})
    need = set(part_bones) | set(anchors) | set(mirrors) | set(mirrors.values())
    body_bones = {b['mParentName'] for b in parts if b['mGroupName'] in body_groups}
    body_bones |= {c['anchor'] for c in cones if c['anchor'] and parts[c['child']]['mGroupName'] in body_groups}
    for b in list(need):
        if b == host or (b not in host_set and b not in body_bones):
            raise SystemExit('bone %s is not below the host %s (a body group?)' % (b, host))
    # the path from each cone's parent bone down to its child bone must be in the table (posing turns subtrees)
    for c in cones:
        top = c['anchor'] if c['anchor'] else part_bones[c['parent']]
        b = src['parent'][part_bones[c['child']]]
        while b is not None and b != top:
            need.add(b)
            b = src['parent'][b]
        if b is None:
            raise SystemExit('%s does not hang from %s' % (part_bones[c['child']], top))
    driven_roots = set(anchors) | {part_bones[c['parent']] for c in cones if c['parent'] is not None} | set(mirrors)
    driven = set()
    for r in driven_roots:
        driven |= descendants(src, r)
    weighted = set(np.array(src['names'])[np.unique(src['BI'][src['BW'] > 0])])
    need |= driven & weighted
    rigid_weighted = sorted(b for b in weighted & (host_set | body_bones) if b != host and b not in driven
                            and b.endswith('_Phy'))
    log['rigid_weighted_phy_bones'] = rigid_weighted
    order = [b for b in src['names'] if b in need]   # glTF joint order is parents first

    def table_parent(b):
        p = src['parent'][b]
        while p is not None and p not in need:
            p = src['parent'][p]
        return p
    for b in order:
        p = table_parent(b)
        if p is not None and order.index(p) > order.index(b):
            raise SystemExit('glTF joints are not parents first at %s' % b)
    # each table root hangs from a source host: the hair's from the head, a garment's from the nearest ancestor
    # that is no dynamics helper (the thigh a trouser panel hangs from); bones below a root take the root's host
    marks = cfg.get('helper_marks', ['_Phy', '_Spo', 'Kdi', '_End'])

    def src_host(b):
        if b in host_set:
            return host
        p = src['parent'][b]
        while p is not None and any(m in p for m in marks):
            p = src['parent'][p]
        if p is None:
            raise SystemExit('no host bone above %s' % b)
        return p
    root_of = {}
    for b in order:
        p = table_parent(b)
        root_of[b] = b if p is None else root_of[p]
    host_of = {b: src_host(root_of[b]) for b in order}
    body_hosts = sorted({h for h in host_of.values() if h != host})

    # bones per group (a bone counts for the group of the nearest particle below it, else above it)
    pg = {b['mParentName']: b['mGroupName'] for b in parts}
    for c in cones:
        if c['anchor']:
            pg.setdefault(c['anchor'], parts[c['child']]['mGroupName'])
    by_group = collections.Counter()
    bone_group = {}
    for b in order:
        below = [pg[d] for d in descendants(src, b) if d in pg]
        a = b
        while not below and a is not None:
            below = [pg[a]] if a in pg else []
            a = src['parent'][a]
        bone_group[b] = below[0] if below else '?'
        by_group[bone_group[b]] += 1
    log['bones_by_group'] = dict(by_group)
    if glm['num_bones'] + len(order) > PALETTE:
        raise SystemExit('palette: %d game bones + %d chain bones > %d; bones by group %s' % (
            glm['num_bones'], len(order), PALETTE, dict(by_group)))

    # the spaces
    rep_bones = sorted({e['bone'] for r in repulsors for e in r['entries']})
    fits = fit_bones(src, pairs_uv, [host] + body_hosts + rep_bones, host)
    borrowed = [b for b in body_hosts if 'borrowed_from' in fits[b]]
    if borrowed:
        raise SystemExit('garment hosts without a fit of their own: %s' % borrowed)
    hf = fits[host]
    log['uv_pairs'] = dict(count=int(len(pairs_uv['src'])), v_flipped=bool(pairs_uv['flip']))
    log['fits'] = {b: {k: (v if not isinstance(v, np.ndarray) else None) for k, v in f.items() if k not in ('R', 't')}
                   for b, f in fits.items()}
    upc = hf['s'] / 100.0   # GLM units per source cm (the glTF is in metres)
    host_game = cfg.get('host_game') or hf['game_bone']
    up = np.array(cfg.get('up', [0.0, 0.0, 1.0]), float)   # the GLM's own up: the host's fit carries the head's tilt
    up /= np.linalg.norm(up)
    g = abs(sm['m_Gravity']['Y']) if abs(sm['m_Gravity']['Y']) > 0 else 980.665
    log['host'] = dict(source=host, game=host_game, upc=upc, up=up.tolist())
    log['body_hosts'] = {h: dict(game=fits[h]['game_bone'], upc=fits[h]['s'] / 100.0,
                                 roots=sum(1 for b in order if root_of[b] == b and host_of[b] == h)) for h in body_hosts}

    bind = {b: rigid_bind(fits[host_of[b]], src['world'][b]) for b in order}
    bidx = {b: i for i, b in enumerate(order)}
    head = {b: bind[b][:3, 3] for b in order}
    game_bones = sorted({fits[e['bone']]['game_bone'] for r in repulsors for e in r['entries']} |
                        {fits[h]['game_bone'] for h in body_hosts})
    bone_hosts = [-1 if host_of[b] == host else game_bones.index(fits[host_of[b]]['game_bone']) for b in order]
    body_group = int(cfg.get('body_group', 0))   # the r_hairSpring* group: 0 the rest, 1 chest, 2 hips

    group_names = []
    particles = []
    for b in parts:
        if b['mGroupName'] not in group_names:
            group_names.append(b['mGroupName'])
        body = host_of[b['mParentName']] != host
        gbits = (chainsio.PARTICLE_BODY | body_group << 8) if body else 0
        particles.append(dict(bone=bidx[b['mParentName']], group=group_names.index(b['mGroupName']) | gbits,
                              radius=b['m_Radius'] * fits[host_of[b['mParentName']]]['s'] / 100.0, gravity_scale=b['mGravityScale'], damping=b['m_Damping'],
                              velocity_damping=b['mVelocityDamping'], constraint_damping=b['mConstraintDamping'],
                              friction=b['m_Friction'], bounciness=b['m_Bounciness'],
                              park_rate=b.get('m_ParkRate', 0.0), fictitious=b.get('mActorFictitiousForce', 0.0),
                              centrifugal=b.get('mActorCentrifugal', 0.0)))
    out_cones = []
    for c in cones:
        pb = c['anchor'] if c['anchor'] else part_bones[c['parent']]
        out_cones.append(dict(child=c['child'], parent=-1 if c['parent'] is None else c['parent'],
                              anchor_bone=bidx[c['anchor']] if c['anchor'] else -1, limit=c['limit'], inner=c['inner'],
                              outer=c['outer'], stretch=c['stretch'], compress=c['compress'],
                              parent_strength=c['parent_strength'],
                              rest=float(np.linalg.norm(head[part_bones[c['child']]] - head[pb]))))
    out_links = [dict(a=l['a'], b=l['b'], stretch=l['stretch'], compress=l['compress'],
                      rest=float(np.linalg.norm(head[part_bones[l['a']]] - head[part_bones[l['b']]]))) for l in links]
    out_rcv = [dict(particles=r['particles'], radii=[particles[p]['radius'] for p in r['particles']]) for r in receivers]
    out_rep = []
    for r in repulsors:
        out_rep.append(dict(entries=[dict(game_bone=game_bones.index(fits[e['bone']]['game_bone']),
                                          bind=apply_point(fits[e['bone']], e['point']).tolist(),
                                          radius=e['radius'] * fits[e['bone']]['s'] / 100.0) for e in r['entries']],
                            flags=chainsio.REP_INVERSE if r['inverse'] else 0))
    out_mirrors = [(bidx[t], bidx[d]) for t, d in mirrors.items()]

    surfaces, ents, stats = render_entries(src, glm, pairs_uv, fits, host, order, bidx,
                                           {b: fits[host_of[b]]['game_bone'] if host_of[b] != host else host_game for b in order},
                                           bone_group)
    log['render'] = stats

    asset = dict(particles=particles, cones=out_cones, links=out_links, receivers=out_rcv, repulsors=out_rep,
                 pairs=pairs, bones=[dict(name=b, parent=-1 if table_parent(b) is None else bidx[table_parent(b)],
                                          bind=chainsio.colmajor(bind[b])) for b in order],
                 mirrors=out_mirrors,
                 host_bone=glm['gla_names'].index(host_game) if host_game in glm['gla_names'] else -1,
                 host_bone_name=host_game, substeps=int(max(1, sm.get('m_SubStep', 1))),
                 lateral_iterations=int(max(1, sm.get('mLateralIter', 1))),
                 collision_iterations=int(cfg.get('collision_iterations', max(1, sm.get('mCollisionIter', 1)))),
                 dt=float(sm['m_Dt']), gravity=(-up * g * upc).tolist(), units_per_cm=upc,
                 flags=chainsio.FLAG_OWN_SKIN | (chainsio.FLAG_BONE_HOSTS if body_hosts else 0),
                 bone_hosts=bone_hosts, game_bones=game_bones, render_surfaces=surfaces, render_entries=ents)
    log['counts'] = dict(particles=len(particles), cones=len(out_cones), links=len(out_links), receivers=len(out_rcv),
                         repulsors=len(out_rep), pairs=len(pairs), bones=len(order), mirrors=len(out_mirrors),
                         game_bones=len(game_bones), render_surfaces=len(surfaces), render_entries=len(ents[0]))
    log['palette'] = dict(gla_bones=glm['num_bones'], hair_bones=len(order), total=glm['num_bones'] + len(order),
                          limit=PALETTE)
    log['particle_groups'] = group_names
    return asset


def render_entries(src, glm, pairs_uv, fits, host, order, bidx, bone_game, bone_group, tol_cm=0.02, loose_cm=1.5):
    """every GLM vertex (all LODs) whose source vertex carries weight on a table bone: that weight on the table bone,
    the rest (-1) on the vertex's own GLM skinning. Every source vertex is placed in the GLM by its region's fit: the
    host's for the head and hair (rigid with the skull at bind, so exact), else its dominant bone's own fit (or the
    nearest fitted ancestor's). GLM vertices are matched to the nearest placed source vertex, one with the same
    texture coordinate first. A match within tol_cm is the same vertex; so is one with the same texture coordinate
    within loose_cm (the converter blends regions at joints). A decimated LOD moves vertices, so at LOD 1 and up a GLM
    vertex the converter skinned to the matched vertex's chain host game bone may also take its nearest source vertex
    within loose_cm; anything else that far off is skin near a chain, not the chain."""
    from scipy.spatial import cKDTree
    host_set = descendants(src, host)
    names = np.array(src['names'])
    dom = names[src['BI'][np.arange(len(src['P'])), np.argmax(src['BW'], axis=1)]]
    others = sorted(set(dom) - host_set)
    rf = dict(fits)
    rf.update(fit_bones(src, pairs_uv, [b for b in others if b not in rf], host, strict=False) if others else {})
    S = np.empty(len(src['P']))
    P = np.empty_like(src['P'])
    for b in set(dom):
        f = fits[host] if b in host_set else rf.get(b, fits[host])   # no fit anywhere above: placed as the head
        m = dom == b
        P[m] = (f['s'] * (f['R'] @ src['P'][m].T)).T + f['t']
        S[m] = f['s'] / 100.0
    tree = cKDTree(P)
    loose_max = loose_cm * S.max()
    tbl = np.full(len(names), -1)
    for b, i in bidx.items():
        tbl[src['index'][b]] = i
    tgame = [bone_game[b] for b in order]
    tgroup = [bone_group.get(b, '?') for b in order]
    TI = tbl[src['BI']]
    TW = src['BW'] * (TI >= 0)
    chained = TW.sum(1) > 1e-4
    vgroup = np.array([tgroup[TI[i, np.argmax(TW[i])]] if chained[i] else '' for i in range(len(TI))])
    uv = src['UV'].astype(np.float64)
    if pairs_uv['flip']:
        uv[:, 1] = 1 - uv[:, 1]
    by_uv = collections.defaultdict(list)   # texture coordinate -> source vertices (the converter keeps them)
    for i, k in enumerate(map(tuple, np.round(uv, 6))):
        by_uv[k].append(i)
    surfaces, es, ev, eb, ew = [], [], [], [], []
    stats = {}
    for lod, rows in enumerate(glm['lods']):
        dists, n_listed, n_loose, n_uv = [], 0, 0, 0
        hit = np.zeros(len(P), bool)
        for r in rows:
            d, nn = tree.query(r['co'], k=8, distance_upper_bound=loose_max)
            listed = []
            for v in range(len(r['co'])):
                same_uv = by_uv.get(tuple(np.round(r['uv'][v].astype(np.float64), 6)))
                si = None
                if same_uv:   # the same vertex, moved at most loose_cm by the converter's blending at joints
                    du = np.linalg.norm(P[same_uv] - r['co'][v], axis=1) / S[same_uv]
                    j = int(np.argmin(du))
                    if du[j] <= loose_cm:
                        si, dcm, by_uv_hit = same_uv[j], float(du[j]), True
                if si is None:
                    ok = np.isfinite(d[v])
                    if not ok.any():
                        continue
                    si, by_uv_hit = nn[v][ok][0], False
                    dcm = d[v][ok][0] / S[si]
                    if dcm > loose_cm:
                        continue
                    if dcm > tol_cm and (lod == 0 or r['dom'][v] not in {tgame[t] for t in TI[si][TW[si] > 0]}):
                        continue
                if not chained[si]:
                    continue
                acc = collections.defaultdict(float)
                for k in range(TI.shape[1]):
                    if src['BW'][si, k] > 0:
                        acc[int(TI[si, k])] += float(src['BW'][si, k])
                items = sorted(acc.items(), key=lambda kv: -kv[1])[:4]
                tot = sum(w for _, w in items)
                items = [(b, w / tot) for b, w in items] + [(-1, 0.0)] * (4 - len(items))
                listed.append((v, [b for b, _ in items], [w for _, w in items]))
                dists.append(dcm)
                hit[si] = True
                if dcm > tol_cm:
                    n_loose += 1
                    n_uv += by_uv_hit
            if listed:
                si_ = len(surfaces)
                surfaces.append(dict(name=r['name'], count=r['count'], lod=lod))
                for v, b, w in listed:
                    es.append(si_)
                    ev.append(v)
                    eb.append(b)
                    ew.append(w)
                n_listed += len(listed)
        dists = np.array(dists) if dists else np.zeros(1)
        st = dict(listed=n_listed, beyond_exact=n_loose, beyond_exact_same_uv=n_uv,
                  match_cm_median=float(np.median(dists)), match_cm_p99=float(np.quantile(dists, 0.99)),
                  match_cm_max=float(dists.max()))
        if lod == 0:   # coverage: chained source vertices some LOD-0 vertex matched, per group
            # coincident duplicates (split normals) count once
            _, uniq, inv = np.unique(np.hstack([np.round(src['P'] * 1e5), np.round(uv * 1e6)]), axis=0,
                                     return_index=True, return_inverse=True)
            uhit = np.zeros(len(uniq), bool)
            np.logical_or.at(uhit, inv.ravel(), hit)
            st['coverage'] = {g: '%d/%d' % (uhit[np.unique(inv.ravel()[vgroup == g])].sum(),
                                            len(np.unique(inv.ravel()[vgroup == g])))
                              for g in sorted(set(vgroup[chained]))}
        stats['lod%d' % lod] = st
    return surfaces, (es, ev, eb, ew), stats


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('char')
    ap.add_argument('--glm', required=True)
    ap.add_argument('--gla', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--report')
    a = ap.parse_args(argv)
    cfg = json.load(open(a.char, encoding='utf-8'))
    src = load_gltf(cfg['gltf'])
    glm = load_glm(a.glm, a.gla)
    log = {}
    asset = build(cfg, src, glm, log)
    n = chainsio.write_asset(a.out, asset)
    chainsio.read_asset(a.out)
    log['bytes'] = n
    if a.report:
        json.dump(log, open(a.report, 'w', encoding='utf-8'), indent=1, default=float)
    short = {k: log[k] for k in ('counts', 'palette', 'host', 'render', 'pinned_coneless_roots', 'kdi_follows_not_ported',
                                 'links_to_kinematic_not_ported',
                                 'rigid_weighted_phy_bones', 'groups', 'rigid_groups', 'point_only',
                                 'duplicate_shapes_dropped', 'clique_pairs')}
    print(json.dumps(short, indent=1, default=float))
    return asset, log


if __name__ == '__main__':
    main()
