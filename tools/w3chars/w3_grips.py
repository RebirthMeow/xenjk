"""Witcher 3 held-item grips: where the job clips put the weapon slot bones (runs inside Blender 5.x).

blender -b -noaudio --python tools/w3chars/w3_grips.py -- <tasks.json> <out.json> [--fps 10]

<tasks.json>: [{"key": ..., "rig": <.w2rig depot path>, "set": <.w2anims depot path>, "clips": [names]}, ...].
For each task the rig is built bare (no mesh) with the add-on's own reader and its bones left in the game's native
frames (do_fix_tail off: no 90-degree tail fix), then each clip is decoded onto it (the add-on's import_anim, as in
w3_export.py --anims) and sampled at --fps. Writes, per task, the rest world matrices and per clip and frame the
world matrices (W3 metres, Z up) of r_hand, r_weapon, l_hand, l_weapon, plus grip = inverse(hand) @ weapon per side.

Why: W3 attaches a held item's entity root to the r_weapon / l_weapon slot bone, children of r_hand / l_hand. At the
rig's bind pose the two coincide, but the job clips carry their own track for the weapon bone (a fixed grip a few cm
into the palm, turned to suit the item), so the item's place relative to the hand comes from the clip, not the rig.
"""
import bpy, sys, os, json, math, importlib
import numpy as np

argv = sys.argv[sys.argv.index('--') + 1:]
TASKS, OUT = argv[0], argv[1]
FPS = float(argv[argv.index('--fps') + 1]) if '--fps' in argv else 10.0
BONES = ('r_hand', 'r_weapon', 'l_hand', 'l_weapon')

ext = next((k for k in bpy.context.preferences.addons.keys() if k.endswith('witcher3_tools')), None)
if ext is None: raise SystemExit('witcher3_tools extension is not enabled')
import_rig = importlib.import_module(ext + '.importers.import_rig')
import_anims = importlib.import_module(ext + '.importers.import_anims')
dc_anims = importlib.import_module(ext + '.CR2W.dc_anims')
repo_file = importlib.import_module(ext + '.CR2W.common_blender').repo_file

def mats(arm):
    return {b: [list(r) for r in (arm.matrix_world @ arm.pose.bones[b].matrix)] for b in BONES if b in arm.pose.bones}

def grip(m, side):
    h, w = m.get(side + '_hand'), m.get(side + '_weapon')
    if h is None or w is None: return None
    return (np.linalg.inv(np.array(h)) @ np.array(w)).tolist()

out = {}
rigs = {}
for t in json.load(open(TASKS)):
    rp = t['rig']
    if rp not in rigs:
        for o in list(bpy.data.objects): bpy.data.objects.remove(o)
        rigs.clear()
        arm = import_rig.import_w3_rig(repo_file(rp.replace('/', chr(92))), do_fix_tail=False)
        rigs[rp] = arm.name
    arm = bpy.data.objects[rigs[rp]]
    if arm.animation_data: arm.animation_data.action = None
    for pb in arm.pose.bones:
        pb.location = (0, 0, 0); pb.rotation_quaternion = (1, 0, 0, 0); pb.rotation_euler = (0, 0, 0); pb.scale = (1, 1, 1)
    bpy.context.view_layer.update()
    rest = mats(arm)
    aset_file = repo_file(t['set'].replace('/', chr(92))); rig_file = repo_file(rp.replace('/', chr(92)))
    rec = dict(rig=rp, set=t['set'], rest=rest, clips={}, missing=[])
    for nm in t['clips']:
        try:
            one = dc_anims.load_bin_anims_single(aset_file, nm, rig_file)
            e = next(x for x in one.animations if x.animation.name == nm)
        except Exception as ex:
            rec['missing'].append([nm, repr(ex)[:200]]); continue
        if arm.animation_data: arm.animation_data.action = None
        for pb in arm.pose.bones:
            pb.location = (0, 0, 0); pb.rotation_quaternion = (1, 0, 0, 0); pb.rotation_euler = (0, 0, 0); pb.scale = (1, 1, 1)
        import_anims.import_anim(bpy.context, 'from_list', e, use_NLA=False, override_select=arm)
        act = arm.animation_data.action if arm.animation_data else None
        if act is None: rec['missing'].append([nm, 'did not import']); continue
        f0, f1 = act.frame_range
        sc = bpy.context.scene; src_fps = sc.render.fps / sc.render.fps_base
        dur = float(getattr(e.animation, 'duration', 0) or (f1 - f0) / src_fps)
        n = max(2, int(round(dur * FPS)) + 1)
        fr = []
        for k in range(n):
            tt = f0 + (f1 - f0) * k / (n - 1)
            sc.frame_set(int(math.floor(tt)), subframe=tt - math.floor(tt))
            m = mats(arm)
            fr.append(dict(m, grip_r=grip(m, 'r'), grip_l=grip(m, 'l')))
        rec['clips'][nm] = dict(duration=dur, frames=fr)
        print('w3_grips: %s %s %d frames' % (t['key'], nm, n), flush=True)
    out[t['key']] = rec
json.dump(out, open(OUT, 'w'))
print('w3_grips: done', flush=True)
