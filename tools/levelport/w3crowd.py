"""w3crowd.py -- maps/<map>.crowd for the cgame's crowd (codemp/cgame/cg_crowd.c): every standing Witcher 3 action
point that a townsperson works in a world where no quest has started, as a spot with a look, a facing and the job's
hours. The cgame keeps all spots as data and puts a pooled character on the nearest ones (W3's own scheme: thousands of
action points, ~100 live NPCs within 60-80 m).

    python w3crowd.py --points life-20261125/townsfolk/action_points.json \
        --packs $XENJK_GAMEDATA/base --out DIR [--map w3_city] [--pilot pilot.json]

Writes DIR/maps/<map>.crowd and DIR/zz_<map>_crowd.pk3 and prints what was kept and why the rest was left out.

With --critters (critters.json from the critter survey) the pigeon and sparrow flocks (W3's flying critter lairs: flight
box, bird limit, species speed) go in as `flock` lines; the birds' packs must be installed beside it.

Choices (no W3 data for them, say so when changing):
- Only four townsfolk looks are converted, so each template goes to the nearest of them by sex and class; children,
  guards, knights, bandits and animals are left out until they have looks.
- Only stand_* jobs (sitting, leaning, kneeling and lying need their own clips and seat heights); rain jobs are left out
  (no rain in the scene).
- Facts are read as in a fresh world: every fact 0 ("CF_Equal 0" and "CF_Less 1" pass, "CF_GreaterEqual 1" fails).
- The looks play the W3 clips already converted for them, whichever job the spot has.
- A flock keeps W3's bird limit up to 64 (the far sparrow lairs ask 75-128; one bird is one Ghoul2 model here); a lair
  with no limit stored gets 32.
"""
import argparse
import collections
import glob
import json
import os
import re
import sys
import tempfile
import zipfile

# look -> the converted clips it plays in turn (names from the look's clips.frames)
LOOKS = {
    'w3b_citizen_m': ['man_work_stand_talking_02', 'man_work_customer_gest_01', 'man_work_stand_talking_04',
                      'man_work_customer_gest_02'],
    'w3b_citizen_f': ['woman_work_stand_looking_at_goods_loop_01', 'woman_work_stand_looking_at_goods_loop_02',
                      'woman_work_stand_looking_at_goods_loop_03'],
    # her calm clips only: the aggressive gestures belong to the arguing job, not to every spot
    'w3b_poor_f': ['high_standing_determined_idle', 'high_standing_aggressive_gesture_weight_shift_01',
                   'high_standing_determined_idle', 'high_standing_aggressive_gesture_weight_shift_02'],
    'w3b_trader': ['man_trader_stand_loop_04', 'man_trader_stand_loop_05', 'man_trader_stand_loop_06',
                   'man_trader_stand_loop_07'],
}

SKIP = re.compile(r'(^|_)(boy|girl|child|kid)|guard|knight|bandit|thug|soldier|cat|dog|horse|chicken|goat|pig|cow|'
                  r'witcher|elf|dwarf|monster|vampire')
# a cameo may take a guard's spot (no W3 guard look yet), never a child's, an animal's or a monster's
CAST_SKIP = re.compile(r'(^|_)(boy|girl|child|kid)|cat|dog|horse|chicken|goat|pig|cow|witcher|elf|dwarf|monster|vampire')
# nor a child's spot or a reserved role's (template or job name): a cameo never stands in there, by cast rule or share
CHILD = r'(^|_)(boy|girl|child|kid)'
NO_CAMEO = re.compile(CHILD)
FEMALE = re.compile(r'woman|girl|waitress|lady|wife|maid|nun|female|_f$')
# Reserved roles are local data (--roles, default w3crowd_roles.json beside this file, not published):
#   {"reserved": "<regex of W3 template/job words no cameo takes>", "female": "<regex of more women's templates>"}
# Read whenever it is there; placing cameos (--cameo or --cast) needs it.
ROLES = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'w3crowd_roles.json')


def load_roles(path):
    global NO_CAMEO, FEMALE
    if not os.path.exists(path):
        sys.exit('w3crowd: placing cameos needs the reserved roles file %s (see ROLES)' % path)
    r = json.load(open(path, encoding='utf-8'))
    NO_CAMEO = re.compile('|'.join([CHILD] + [r['reserved']] * bool(r.get('reserved'))))
    if r.get('female'):
        FEMALE = re.compile(FEMALE.pattern + '|' + r['female'])


POOR = re.compile(r'poor|peasant|basket|beggar|drunk|worker|servant')
TRADER = re.compile(r'merchant|trader|vendor|seller|shopkeeper|innkeeper|baker|butcher|smith')


# flock species -> (look, model folder, root bone, yaw offset (90: build_rig.py leaves a critter facing -Y; a person's GLA turns it back, a critter's does not), speed in units a second: W3 boid_species.xml idle speed)
BIRDS = {
    'Pigeons': ('w3_pigeon', 'models/w3critters/w3_pigeon', 'Root', 90, 11.75 * 37.5),
    'Sparrows': ('w3_sparrow', 'models/w3critters/w3_sparrow', 'Root', 90, 11.0 * 37.5),
}
ORIGIN, UPM = (-535.0, -1327.5, 0.0), 37.5      # game metres -> map units (critters.json, action_points.json)


def bird_clips(packs, look, folder):
    """the beat and the glide (first, end) from the bird's .frames (first count loops)"""
    names = sorted(glob.glob(os.path.join(packs, 'zz_w3_critter_%s_*.pk3' % look.split('_', 1)[1])))
    if not names:
        raise SystemExit('no pack for %s in %s' % (look, packs))
    with zipfile.ZipFile(names[-1]) as z:
        text = z.read('%s/%s.frames' % (folder, look)).decode()
    t = {f[0]: (int(f[1]), int(f[1]) + int(f[2])) for f in (l.split() for l in text.splitlines())
         if f and not f[0].startswith('//')}
    return t['boid_fly'], t['boid_glide']


def flocks(path, packs):
    lairs = json.load(open(path))['flying_lairs']
    head, lines, used = [], [], set()
    for l in lairs:
        if l['species'] not in BIRDS or 'quest' in l['layer']:
            continue
        look, folder, root, yaw, speed = BIRDS[l['species']]
        if look not in used:
            used.add(look)
            fly, glide = bird_clips(packs, look, folder)
            head.append('look %s %s/model.glm %s/model_default.skin 1 %s %g\n' % (look, folder, folder, root, yaw))
            head.append('clips %s %d %d %d %d\n' % ((look,) + fly + glide))
        lo, hi = ([(v - o) * UPM for v, o in zip(c, ORIGIN)] for c in l['area_box'])
        n = min(64, l['spawnLimit'] or 32)
        lines.append('flock %s %.0f %.0f %.0f %.0f %.0f %.0f %d %.0f\n' % (look, *lo, *hi, n, speed))
    return head, lines


# community animal template -> look (models/players/<look>/, its clips.frames played in turn), root bone, yaw offset
ANIMALS = {
    'dog.w2ent': 'w3a_dog', 'cat.w2ent': 'w3a_cat', 'pig.w2ent': 'w3a_pig',
    'horse_background_no_saddle.w2ent': 'w3a_horse',
}
ANIMAL_RIG = ('Root', 90)       # build_rig.py critters: their own skeleton, facing -Y


def animals(path, packs):
    """the community animals' spots (critters.json community_animals: a spawn tree entry's nodes, its quantity of
    them); hours from the entry's tags: "night" ones 20-5, the rest all day (the spawn trees' time conditions were not
    read: no data anchor for that split)"""
    entries = json.load(open(path))['community_animals']
    head, lines, seen, used = [], [], set(), {}
    for e in entries:
        looks = [ANIMALS.get(t.split('/')[-1]) for t in e['templates']]
        if len(looks) != 1 or not looks[0]:
            continue        # animals that come with a person (trick dog shows) or are not converted
        look = looks[0]
        if look not in used:
            names = sorted(glob.glob(os.path.join(packs, 'zz_%s_clips_*.pk3' % look)))
            if not names:
                print('no clips pack for', look, '- left out')
                used[look] = None
                continue
            with zipfile.ZipFile(names[-1]) as z:
                text = z.read('models/players/%s/clips.frames' % look).decode()
            clips = [(int(f[1]), int(f[2])) for f in (l.split() for l in text.splitlines())
                     if f and not f[0].startswith('//')]
            head.append('look %s models/players/%s/model.glm models/players/%s/model_default.skin 1 %s %g\n'
                        % ((look, look, look) + ANIMAL_RIG))
            head.append('clips %s %s\n' % (look, ' '.join('%d %d' % c for c in clips)))
            used[look] = True
        if not used[look]:
            continue
        night = any('night' in t for t in e['spawn_tags'])
        on, off = (20, 5) if night else (0, 0)
        for n in e['nodes'][:max(e['quantity'])]:
            key = (look, round(n['pos'][0], 1), round(n['pos'][1], 1))
            if key in seen:
                continue        # day and night sets share nodes
            seen.add(key)
            x, y, z = [(v - o) * UPM for v, o in zip(n['pos'], ORIGIN)]
            # the survey stored no facing for these nodes (all 0): a fixed made-up one per node, no data anchor
            yaw = n.get('yaw') or (int(abs(x) * 31 + abs(y) * 17) % 360)
            lines.append('spot %s %.1f %.1f %.1f %.1f %g %g\n' % (look, x, y, z, yaw, on, off))
    return head, lines


# cameos: one of our own converted characters standing in on a share of the spots a look would take (--cameo
# model:look:share). They play stock JKA idles (every xenjk humanoid GLA starts with the stock frames,
# _humanoid/animation.cfg): BOTH_STAND9IDLE1, BOTH_STAND1IDLE1, BOTH_STAND1_TALK1.
CAMEO_CLIPS = ((15880, 16030), (14793, 14943), (14978, 15008))
UNROLL = 40         # a job's loop entries a repeated group may take (the cgame holds 48)
FOREVER_S = 120     # a W3 loop with no count (until the worker leaves) runs this long before the job goes round
CAMEO_LIFT = 24     # their lowest ankle at -19.5, the W3 job frames' at +4..6 (Faye's GLA, 2026-11-27)


# a cameo's sex: which of a job's branches (man / woman clips) it plays
CAMEO_SEX = {'fmadc_lust': 'woman', 'bebop_faye_suit': 'woman', 'bebop_faye_cs': 'woman', 'bake_hitagi_normal': 'woman',
             'fma_rizahawkeye_blackuniform': 'woman', 'ff13_lightning': 'woman'}
LOOK_SEX = {'w3b_citizen_m': 'man', 'w3b_trader': 'man', 'w3b_citizen_f': 'woman', 'w3b_poor_f': 'woman'}
# where a cameo's job clips come from (the townsfolk GLA of that sex, gla_retarget.py)
CAMEO_SRC = {'man': 'w3b_citizen_m', 'woman': 'w3b_citizen_f'}


def look_sex(look):
    return LOOK_SEX.get(look) or CAMEO_SEX.get(look, 'man')


def safe(name):
    return re.sub(r'[^A-Za-z0-9_]+', '_', name).strip('_')


class Jobs:
    """job_clips.json (W3 job trees: start, loops, stop per sex, frames per townsfolk model), props.json (held items),
    and the cameos' appended frames (gla_retarget.py reports, src range -> dst range)"""

    def __init__(self, path, props, cameo_dir, branches=None):
        self.jobs = json.load(open(path))['jobs']
        # the job trees themselves (job_branches.py's branches.json): node iterations and loops, which job_clips.json's
        # flat 'loops' leave out (a sweeper's 30 sweeps played once, the broom picked up and put down every 9 s)
        self.trees = json.load(open(branches))['jobs'] if branches else {}
        self.tree_stats = collections.Counter()
        self.props = json.load(open(props))['props'] if props else {}
        self.maps = {}
        if cameo_dir:
            for f in glob.glob(os.path.join(cameo_dir, '*.json')):
                r = json.load(open(f))
                if 'cameo' in r:
                    self.maps[r['cameo']] = {(a, b): (c, d) for a, b, c, d in r.get('mapping', [])}
        self.lines, self.names, self.prop_lines = [], {}, {}
        self.need = collections.defaultdict(set)    # cameo -> (src model, clip first, end)
        self.missing = collections.Counter()

    def branch(self, key, look):
        j = self.jobs.get(key)
        b = (j or {}).get(look_sex(look)) or []
        return b[0] if b else None

    def tree(self, key, look):
        """the job tree node of the branch() above (the first of the look's sex), None without branches.json"""
        t = [b for b in (self.trees.get(key) or {}).get('branches', []) if b['sex'] == look_sex(look)]
        return t[0]['node'] if t else None

    def play_order(self, node, have, seconds):
        """(start, [[clip, times], ...], stop) from a W3 job tree: a node plays its enter action, its children in order
        (all of them again 'iterations' times when looped; a looped node with no count until the worker leaves) and its
        leave action. The spot's own node and any lone child without actions of its own pass through (their enter and
        leave are the job's start and stop); the job's loops repeat as W3 runs the tree again when it ends. A loop with
        no count runs FOREVER_S; a repeated group of several clips is written out (at most UNROLL entries), a repeated
        single clip is one entry with a count. Clips missing from job_clips.json ('have') are left out; the trees name
        some clips as their animation's title ('NPC (female) standing ...'), job_clips.json by its name ('NPC_female_
        standing ...'): they are matched with runs of anything but letters and digits as one '_'."""
        def norm(n):
            return re.sub('[^0-9a-z]+', '_', n.lower()).strip('_')
        names = {norm(c): c for c in have}

        def act(a):
            if not a or not a['anim']:
                return None
            if norm(a['anim']) not in names:
                self.tree_stats['tree clips not in job_clips.json (left out)'] += 1
            return names.get(norm(a['anim']))

        def body(n):
            out = []
            if act(n['enter']):
                out.append([act(n['enter']), 1])
            inner = []
            for k in n['kids']:
                inner += body(k)
            if inner and (n['looped'] or (n['iterations'] or 0) > 1):
                it = n['iterations'] if (n['iterations'] or 0) > 1 else None
                if it is None:
                    self.tree_stats['loops with no count'] += 1
                    it = max(1, int(FOREVER_S / max(0.5, sum(seconds(c) * t for c, t in inner)) + 0.5))
                if len(inner) == 1:
                    inner[0][1] *= it
                else:
                    reps = max(1, min(it, UNROLL // len(inner)))
                    if reps < it:
                        self.tree_stats['repeated groups shortened'] += 1
                    inner = [list(x) for _ in range(reps) for x in inner]
            out += inner
            if act(n['leave']):
                out.append([act(n['leave']), 1])
            return out

        # through a lone child that is a node of its own (one with children), not into a leaf: a leaf is a loop
        while not (node['enter'] or node['leave']) and len(node['kids']) == 1 and node['kids'][0]['kids']:
            node = node['kids'][0]
        if not node['kids']:
            return None, body(node), None
        seq = []
        for k in node['kids']:
            seq += body(k)
        merged = []
        for c, t in seq:
            if merged and merged[-1][0] == c:
                merged[-1][1] += t
            else:
                merged.append([c, t])
        return act(node['enter']), merged, act(node['leave'])

    def frames(self, look, clip):
        """(first, end) on the look's GLA, None when the cameo's GLA does not have it yet"""
        sex = look_sex(look)
        if look in LOOK_SEX:
            return tuple(clip['frames'][look])
        src = tuple(clip['frames'][CAMEO_SRC[sex]])
        self.need[look].add(src)
        return self.maps.get(look, {}).get(src)

    def prop(self, item, sex, bone=False):
        """a prop line's name. The townsfolk hold it on the *r_hand / *l_hand tag, where its offset was measured; a
        cameo (bone=True) on the hand bone: a tag's frame is each model's own (its hand mesh), the bone turns as the W3
        hand in every frame (gla_retarget keeps the source's global rotations), so the bone offset carries over.
        props.json's bone offsets are in the GLA bone frame (its BasePoseMat, scaled 0.64, so the axis rows are 1.5625
        long): written here rigid (G2API_GetBoltMatrix normalises the bolt) and turned as MP's bolts are"""
        P = self.props.get(item)
        if not P or 'model' not in P:
            self.missing['item ' + item] += 1
            return None
        name = safe(item).lower() + '_' + sex[0] + ('_bone' if bone else '')
        if name not in self.prop_lines:
            off = P.get('offsets', {}).get(sex) or {}
            if bone:
                o = off.get('bone') or P['bone_offset']
                k = 3.0 / sum(sum(v * v for v in r) ** 0.5 for r in o['axis'])
                # MP's G2API_GetBoltMatrix hands back the bolt turned 90 degrees (its column 0 is the bone's -y, its
                # column 1 the bone's x: "lots of game code is written to assume this 90 degree offset"), so a vector v
                # in the bone's frame is (-v[1], v[0], v[2]) in the bolt's
                turn = lambda v: [-k * v[1], k * v[0], k * v[2]]
                o = dict(origin=turn(o['origin']), axis=[turn(r) for r in o['axis']])
                bolt = P['bone']
            else:
                o = off.get('tag') or P['offset']
                bolt = P['bolt']
            a = o['axis']
            self.prop_lines[name] = 'prop %s %s %s %s %s %s %s\n' % (
                name, P['model'], bolt, ' '.join('%.4f' % v for v in o['origin']),
                ' '.join('%.5f' % v for v in a[0]), ' '.join('%.5f' % v for v in a[1]), ' '.join('%.5f' % v for v in a[2]))
        return name

    def job(self, key, look):
        """the job's name for a spot line, writing its job line the first time; None: the look's own clips"""
        if (key, look) in self.names:
            return self.names[(key, look)]
        b = self.branch(key, look)
        name = None
        if b and b['loops']:
            parts, ok = [], True

            def clip(role, n, times=1):
                nonlocal ok
                c = b['clips'][n]
                f = self.frames(look, c)
                if not f:
                    ok = False
                    return
                m = c.get('actor_move') or [0, 0, 0]
                parts.append('%s %d %d %.2f %.2f %.2f' % (role, f[0], f[1], m[0], m[1], m[2])
                             + (' times %d' % times if times > 1 else ''))
            node = self.tree(key, look)
            if node:
                start, loops, stop = self.play_order(node, b['clips'], lambda c: b['clips'][c]['seconds'])
                self.tree_stats['jobs from their tree'] += 1
            if not node or not loops:
                if node:
                    self.tree_stats['trees without a clip of job_clips.json (its flat order kept)'] += 1
                start, loops, stop = b.get('start'), [[n, 1] for n in b['loops']], b.get('stop')
            if start:
                clip('start', start)
            if stop:
                clip('stop', stop)
            for n, t in loops[:48]:
                clip('loop', n, t)
            items = b.get('items') or self.jobs[key].get('items') or []
            for it in items[:2]:
                # the tag offsets hold only on the model they were measured on (props.json converted_rig: citizen_m,
                # citizen_f); every other look holds on the hand bone (poor_f's broom missed her hands, screenpos
                # 2026-11-28 "broom held weirdly")
                pn = self.prop(it, look_sex(look), bone=look != CAMEO_SRC[look_sex(look)])
                if pn:
                    parts.append('prop ' + pn)
            if ok:
                base = safe(re.split(r'[\\/]', key)[-1].rsplit('.', 1)[0]).lower()
                name = base
                k = 2
                while name in self.names.values() and (look, name) in {(l, v) for (_, l), v in self.names.items()}:
                    name = '%s_%d' % (base, k)
                    k += 1
                self.lines.append('job %s %s %s\n' % (look, name, ' '.join(parts)))
            else:
                self.missing['cameo frames not built: ' + look] += 1
        else:
            self.missing['no %s branch' % look_sex(look)] += 1
        self.names[(key, look)] = name
        return name


G2_FRAMES = 100000      # G2API_SetBoneAnim (rd-vulkan G2_API.cpp, as stock JKA) plays no frame at or past this


def frame_ranges(line):
    """[(first, end)] of a clips or job line, and a function that writes the line again with the frames mapped"""
    f = line.split()
    if f[0] == 'clips':
        n = [int(v) for v in f[2:]]
        rs = list(zip(n[::2], n[1::2]))
        return rs, lambda m: ' '.join(f[:2] + ['%d %d' % (m(a), m(a) + b - a) for a, b in rs]) + '\n'
    rs, at, i = [], [], 3
    while i < len(f):
        if f[i] in ('start', 'stop', 'loop'):
            rs.append((int(f[i + 1]), int(f[i + 2])))
            at.append(i + 1)
            i += 6
        else:
            i += 2      # times n, prop name

    def write(m):
        g = list(f)
        for (a, b), k in zip(rs, at):
            g[k], g[k + 1] = str(m(a)), str(m(a) + b - a)
        return ' '.join(g) + '\n'
    return rs, write


def engine_file(packs, name):
    """the pack in the install the engine reads <name> from (the last in its upper-cased order), and the member"""
    hit = None
    for pk in sorted(glob.glob(os.path.join(packs, '*.pk3')), key=lambda q: os.path.basename(q).upper()):
        try:
            with zipfile.ZipFile(pk) as z:
                for m in z.namelist():
                    if m.lower() == name.lower():
                        hit = (pk, m)
        except zipfile.BadZipFile:
            pass
    return hit


def static_jobs(lines, packs):
    """job lines whose loops hold one frame throughout are commented out ("# static-clips"), and their spots fall back
    to the look's own clips. A clip decoded from a set whose copy lacks the body tracks converts to the bind pose: the
    herald's man_noble_announcing_* came from assasination_letter.w2anims, whose copies carry only the root, trajectory
    and IK tracks (dlc/bob man_work.w2anims holds them whole), and he stood arms out (report 2026-11-28 "frozen and
    missing texture"). Returns the names left out."""
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'cloth', 'pipeline', 'skeleton'))
    import jkagla
    glas, out = {}, []
    for i, l in enumerate(lines):
        f = l.split()
        if not f or f[0] != 'job' or f[1] not in LOOKS:
            continue
        if f[1] not in glas:
            src = engine_file(packs, 'models/players/_humanoid/%s.gla' % f[1])
            glas[f[1]] = None
            if src:
                tmp = os.path.join(tempfile.gettempdir(), '_static_%s.gla' % f[1])
                with zipfile.ZipFile(src[0]) as z:
                    open(tmp, 'wb').write(z.read(src[1]))
                glas[f[1]] = jkagla.read(tmp)['idx']
                os.remove(tmp)
        idx = glas[f[1]]
        if idx is None:
            continue
        loops = [(int(f[k + 1]), int(f[k + 2])) for k in range(3, len(f) - 2) if f[k] == 'loop']
        if loops and all(b <= len(idx) and (idx[a:b] == idx[a]).all() for a, b in loops):
            lines[i] = '# static-clips ' + l
            out.append('%s %s' % (f[1], f[2]))
    if out:
        print('jobs left out, their loops one frame throughout:', out)
    return out


def compact_looks(lines, packs, out):
    """a townsfolk look whose clips reach frame G2_FRAMES (w3b_citizen_m's GLA: 21,376 stock JKA frames + 98,176 W3
    ones = 119,552; its jobs past 100,000 stood in the GLA's frame 0, a T-pose half in the ground) gets a crowd model of
    its own: crowd.glm (its model.glm with the animation pointed elsewhere) on <look>_crowd.gla holding only the frames
    the crowd plays, in order. The look's own GLA stays as it is (a player model needs the stock frames)."""
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'cloth', 'pipeline', 'skeleton'))
    import jkagla
    import numpy as np
    used = collections.defaultdict(list)
    for l in lines:
        f = l.split()
        if f and f[0] in ('clips', 'job') and f[1] in LOOKS:
            used[f[1]] += frame_ranges(l)[0]
    packs_out = []
    for look, rs in sorted(used.items()):
        if max(b for a, b in rs) < G2_FRAMES:
            continue
        spans = []
        for a, b in sorted(set(rs)):
            if spans and a <= spans[-1][1]:
                spans[-1][1] = max(spans[-1][1], b)
            else:
                spans.append([a, b])
        base, at = {}, 0
        for a, b in spans:
            base[a] = at
            at += b - a
        starts = [a for a, b in spans]

        def m(fr):
            import bisect
            a = starts[bisect.bisect_right(starts, fr) - 1]
            return base[a] + fr - a
        glm_src = engine_file(packs, 'models/players/%s/model.glm' % look)
        gla_name = 'models/players/_humanoid/%s' % look
        gla_src = engine_file(packs, gla_name + '.gla')
        with zipfile.ZipFile(glm_src[0]) as z:
            glm = bytearray(z.read(glm_src[1]))
        assert glm[:4] == b'2LGM' and glm[72:136].split(b'\0')[0].decode().lower() == gla_name.lower(), glm_src
        with zipfile.ZipFile(gla_src[0]) as z:
            tmp = os.path.join(out, '_%s.gla' % look)
            open(tmp, 'wb').write(z.read(gla_src[1]))
        g = jkagla.read(tmp)
        os.remove(tmp)
        frames = np.concatenate([np.arange(a, b) for a, b in spans])
        keep, idx = np.unique(g['idx'][frames], return_inverse=True)
        idx = idx.reshape(len(frames), -1)
        new_gla = gla_name + '_crowd'
        glm[72:136] = new_gla.encode().ljust(64, b'\0')
        gla_path = os.path.join(out, '_%s_crowd.gla' % look)
        jkagla.write(gla_path, new_gla, g['scale'], g['bones'], idx, g['pool'][keep])
        pk3 = os.path.join(out, 'zz_%s_crowd_a.pk3' % look)
        with zipfile.ZipFile(pk3, 'w', zipfile.ZIP_DEFLATED) as z:
            z.writestr('models/players/%s/crowd.glm' % look, bytes(glm))
            z.write(gla_path, new_gla + '.gla')
        os.remove(gla_path)
        for i, l in enumerate(lines):
            f = l.split()
            if f and f[0] == 'look' and f[1] == look:
                lines[i] = l.replace('models/players/%s/model.glm' % look, 'models/players/%s/crowd.glm' % look)
            elif f and f[0] in ('clips', 'job') and f[1] == look:
                lines[i] = frame_ranges(l)[1](m)
        packs_out.append(pk3)
        print('crowd model %s: %d of %d frames (%s, %s) -> %s (%d bytes)' % (
            look, len(frames), g['numFrames'], os.path.basename(glm_src[0]), os.path.basename(gla_src[0]), pk3,
            os.path.getsize(pk3)))
    return packs_out


def look_for(template):
    """the converted look a template's townsperson becomes, or None to leave it out"""
    t = re.split(r'[\\/]', template or '')[-1].rsplit('.', 1)[0].lower()
    if not t or SKIP.search(t):
        return None
    if FEMALE.search(t):
        return 'w3b_poor_f' if POOR.search(t) else 'w3b_citizen_f'
    if TRADER.search(t):
        return 'w3b_trader'
    return 'w3b_citizen_m'


def spot_hash(q3, salt=0):
    """0..1 from a spot's place (salt: one draw per cast rule, so rules do not share a draw)"""
    return ((int(abs(q3[0]) * 7) * 2654435761 + int(abs(q3[1]) * 13) * 40503 + salt * 97531) % 100000) / 100000.0


def facts_pass(conds):
    """a fresh world: every fact is 0"""
    for c in conds:
        m = re.match(r'fact (\S+) (CF_\w+) (-?\d+)', c)
        if not m:
            continue
        op, v = m.group(2), int(m.group(3))
        ok = {'CF_Equal': 0 == v, 'CF_NotEqual': 0 != v, 'CF_Less': 0 < v, 'CF_LessEqual': 0 <= v,
              'CF_Greater': 0 > v, 'CF_GreaterEqual': 0 >= v}.get(op)
        if ok is None:
            raise ValueError('fact condition ' + c)
        if not ok:
            return False
    return True


def hours(conds):
    """(on, off) from an "HH:MM-HH:MM" condition, (0, 0) for all day"""
    for c in conds:
        m = re.match(r'(\d+):(\d+)-(\d+):(\d+)$', c)
        if m:
            a, b, c2, d = map(int, m.groups())
            on, off = a + b / 60.0, c2 + d / 60.0
            if off >= 24.0 and on == 0.0:
                return 0.0, 0.0
            return on, off % 24.0
    return 0.0, 0.0


def clip_tables(packs):
    """look -> {clip name: (first, last)}, from the newest clips pack of each look in the install"""
    out = {}
    for look in LOOKS:
        names = sorted(glob.glob(os.path.join(packs, 'zz_%s_clips_*.pk3' % look)))
        if not names:
            raise SystemExit('no clips pack for %s in %s' % (look, packs))
        with zipfile.ZipFile(names[-1]) as z:
            text = z.read('models/players/%s/clips.frames' % look).decode()
        out[look] = {f[0]: (int(f[1]), int(f[2])) for f in (l.split() for l in text.splitlines())
                     if f and not f[0].startswith('//')}
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--points', required=True)
    ap.add_argument('--packs', required=True, help='the folder holding the looks\' installed packs')
    ap.add_argument('--out', required=True)
    ap.add_argument('--map', default='w3_city')
    ap.add_argument('--critters', help='critters.json: pigeon and sparrow flocks, community animals')
    ap.add_argument('--cameo', action='append', default=[],
                    help='model:look:share, e.g. bebop_spike:w3b_citizen_m:0.03 (models/players/<model>, default skin)')
    ap.add_argument('--cast', help='cast.json: cameo roles by W3 job/template (replaces --cameo shares)')
    ap.add_argument('--jobs', help='job_clips.json: W3 job trees per spot (start, loops, stop)')
    ap.add_argument('--props', help='props.json: the jobs\' held items')
    ap.add_argument('--branches', help='branches.json (job_branches.py): the job trees, for their iterations and loops')
    ap.add_argument('--cameo-glas', help='folder of gla_retarget.py reports (cameo frames); --cameo-needs writes what to build')
    ap.add_argument('--cameo-needs', help='write the clips each cameo needs on its GLA (json) here')
    ap.add_argument('--pilot', help='pilot.json: spots already standing as misc_model_ghoul2 are left out')
    ap.add_argument('--roles', default=ROLES, help='reserved roles json (see ROLES); needed with --cameo or --cast')
    a = ap.parse_args()
    if a.cameo or a.cast or os.path.exists(a.roles):
        load_roles(a.roles)

    tables = clip_tables(a.packs)
    points = json.load(open(a.points))['action_points']
    pilot = [s['q3'] for s in json.load(open(a.pilot))['spots']] if a.pilot else []
    why = collections.Counter()
    looks = collections.Counter()
    sched = collections.Counter()
    spots, placed = [], []
    cameos = [(m, l, float(f)) for m, l, f in (c.split(':') for c in a.cameo)]
    cast = json.load(open(a.cast))['rules'] if a.cast else []
    for r in cast:
        r['_job'] = re.compile(r['job']) if r.get('job') else None
        r['_tmpl'] = re.compile(r['template']) if r.get('template') else None
    cast_n = collections.Counter()
    J = Jobs(a.jobs, a.props, a.cameo_glas, a.branches) if a.jobs else None
    for p in points:
        jobs = [re.split(r'[\\/]', c.get('job') or '')[-1] for c in p.get('components', [])]
        trees = [(c.get('job') or '').lower() for c in p.get('components', [])]
        if not any(j.startswith('stand') for j in jobs):
            why['not a standing job'] += 1
            continue
        if all('\\rain\\' in t or '/rain/' in t for t in trees):
            why['rain job'] += 1
            continue
        if not p.get('used_by'):
            why['nobody works it'] += 1
            continue
        if any(abs(p['q3'][0] - q[0]) < 16 and abs(p['q3'][1] - q[1]) < 16 and abs(p['q3'][2] - q[2]) < 32
               for q in pilot):
            why['a pilot townsperson stands there'] += 1
            continue
        job = [j for j in jobs if j.startswith('stand')][0].rsplit('.', 1)[0].lower()
        job_key = [c.get('job') for c, j in zip(p.get('components', []), jobs) if j.startswith('stand')][0]
        chosen = None
        no_cameo = bool(NO_CAMEO.search(job))
        for u in p['used_by']:
            conds = list(u.get('when') or []) or list(p.get('when') or [])
            if not facts_pass(conds):
                continue
            t = re.split(r'[\\/]', u.get('template') or '')[-1].rsplit('.', 1)[0].lower()
            sex = 'w' if FEMALE.search(t) else 'm'
            look = None
            no_cameo = no_cameo or bool(NO_CAMEO.search(t))
            # cast rules first: a cameo can take a spot no W3 look covers (guards)
            for i, r in enumerate(cast if not (CAST_SKIP.search(t) or no_cameo) else []):
                if r.get('sex') and r['sex'] != sex:
                    continue
                if r['_job'] and not r['_job'].search(job):
                    continue
                if r['_tmpl'] and not r['_tmpl'].search(t):
                    continue
                if spot_hash(p['q3'], i + 1) < r['share']:
                    look = r['model']
                    cast_n[(r['model'], r['why'][:40])] += 1
                    break
            look = look or look_for(u.get('template'))
            if look:
                chosen = (look, hours(conds + list(p.get('when') or [])))
                break
        if not chosen:
            why['no worker in a fresh world with a look'] += 1
            continue
        look, (on, off) = chosen
        # the same spots on every run: a hash of the spot's place, not a random draw
        h = spot_hash(p['q3'])
        for m, l, f in ([] if no_cameo else cameos):
            if l == look:
                if h < f:
                    look = m
                    break
                h -= f
        looks[look] += 1
        sched['%g-%g' % (on, off)] += 1
        x, y, z = p['q3']
        jn = J.job(job_key, look) if J else None
        if any(d[0] == look and d[1] == jn and d[2] == (on, off) and abs(d[3][0] - x) < 12 and abs(d[3][1] - y) < 12
               and abs(d[3][2] - z) < 32 for d in placed):
            why['a copy of a kept spot (place, look, job, hours: W3 layers repeat action points)'] += 1
            continue
        placed.append((look, jn, (on, off), (x, y, z)))
        spots.append('spot %s %.1f %.1f %.1f %.1f %g %g%s\n' % (look, x, y, z, p['q3_angle'], on, off,
                                                              ' ' + jn if jn else ''))

    head = ['# %s townsfolk: %d standing W3 action points (w3crowd.py from %s)\n'
            % (a.map, len(spots), os.path.basename(a.points))]
    for look, clips in LOOKS.items():
        head.append('look %s models/players/%s/model.glm models/players/%s/model_default.skin 1\n' % (look, look, look))
        head.append('clips %s %s\n' % (look, ' '.join('%d %d' % tables[look][c] for c in clips)))
    for m in sorted(set([c[0] for c in cameos] + [r['model'] for r in cast])):
        # the stock idles stand with the feet 24 under the origin (JKA's player box), the W3 job frames on it
        head.append('look %s models/players/%s/model.glm models/players/%s/model_default.skin 1 model_root 0 %g\n'
                    % (m, m, m, CAMEO_LIFT))
        head.append('clips %s %s\n' % (m, ' '.join('%d %d' % c for c in CAMEO_CLIPS)))
    if J:
        head += list(J.prop_lines.values()) + J.lines
        print('jobs: %d job lines, %d props, spots with a job %d' % (len(J.lines), len(J.prop_lines),
                                                                    sum(1 for l in spots if len(l.split()) > 8)))
        print('job gaps:', dict(J.missing.most_common(12)))
        print('job trees:', dict(J.tree_stats))
        if a.cameo_needs:
            src = {}
            for look, rs in J.need.items():
                sex = look_sex(look)
                src[look] = dict(sex=sex, src=CAMEO_SRC[sex], ranges=sorted(rs))
            json.dump(src, open(a.cameo_needs, 'w'), indent=1)
            print('cameo needs:', {k: len(v['ranges']) for k, v in src.items()}, '->', a.cameo_needs)
    fl = []
    if a.critters:
        fh, fl = flocks(a.critters, a.packs)
        ah, al = animals(a.critters, a.packs)
        head += fh + ah
        spots += al
        print('animals:', len(al), dict(collections.Counter(l.split()[1] for l in al)))
    os.makedirs(os.path.join(a.out, 'maps'), exist_ok=True)
    head = [l if l.endswith('\n') else l + '\n' for l in head]
    static_jobs(head, a.packs)
    compact_looks(head, a.packs, a.out)
    for l in head:
        f = l.split()
        if f and f[0] in ('clips', 'job') and f[1] in LOOKS and max([b for _, b in frame_ranges(l)[0]] or [0]) >= G2_FRAMES:
            raise SystemExit('frames past %d left in: %s' % (G2_FRAMES, l[:80]))
    path = os.path.join(a.out, 'maps', a.map + '.crowd')
    with open(path, 'w', encoding='latin-1', newline='\n') as f:
        f.write(''.join(head + spots + fl))
    pk3 = os.path.join(a.out, 'zz_%s_crowd.pk3' % a.map)
    with zipfile.ZipFile(pk3, 'w', zipfile.ZIP_DEFLATED) as z:
        z.write(path, 'maps/%s.crowd' % a.map)
    print('%d of %d action points kept -> %s (%d bytes)' % (len(spots), len(points), pk3, os.path.getsize(path)))
    print('looks:', dict(looks))
    for k, n in sorted(cast_n.items()):
        print('  cast %-30s %4d  %s' % (k[0], n, k[1]))
    print('flocks:', len(fl), 'birds:', sum(int(l.split()[8]) for l in fl))
    print('hours:', dict(sched.most_common(8)))
    print('left out:', dict(why))


if __name__ == '__main__':
    sys.exit(main())
