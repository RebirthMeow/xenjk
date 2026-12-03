"""Reference stills of an imported W3 look with the add-on's own materials (Cycles), to set beside the in-game shots.

blender -b <export dir>/import.blend -noaudio --python tools/w3chars/w3_render_ref.py -- <out prefix> [--samples 32]
    [--size 500x720] [--views front:0,front34:30,side:90,back:180,face:0f]

import.blend is written by w3_export.py --save-blend. The character faces +Y; view angles turn the camera about Z
from the front (degrees, counter-clockwise seen from above; a trailing f frames the face). Neutral light: a grey world
and one soft key light from the front left, no game lighting. Writes <out prefix>_<view>.png.
"""
import bpy, sys, math
from mathutils import Vector

argv = sys.argv[sys.argv.index('--') + 1:]
OUT = argv[0]
def opt(n, d):
    return argv[argv.index(n) + 1] if n in argv else d
SAMPLES = int(opt('--samples', 32)); W, H = (int(x) for x in opt('--size', '500x720').split('x'))
VIEWS = [v.split(':') for v in opt('--views', 'front:0,front34:30,side:90,back:180,face:0f').split(',')]

sc = bpy.context.scene
sc.render.engine = 'CYCLES'; sc.cycles.device = 'CPU'; sc.cycles.samples = SAMPLES
sc.render.resolution_x, sc.render.resolution_y = W, H; sc.render.film_transparent = False
sc.view_settings.view_transform = 'Standard'
world = bpy.data.worlds.new('ref') if sc.world is None else sc.world
sc.world = world; world.use_nodes = True
bg = world.node_tree.nodes.get('Background') or world.node_tree.nodes.new('ShaderNodeBackground')
bg.inputs[0].default_value = (0.45, 0.45, 0.47, 1); bg.inputs[1].default_value = 0.9
out = next((n for n in world.node_tree.nodes if n.type == 'OUTPUT_WORLD'), None) or world.node_tree.nodes.new('ShaderNodeOutputWorld')
world.node_tree.links.new(bg.outputs[0], out.inputs[0])

meshes = [o for o in bpy.data.objects if o.type == 'MESH' and not o.hide_render
          and not any('shadowmesh' in str(m.get('witcher3_mat_base', '')) for m in o.data.materials if m)]
dg = bpy.context.evaluated_depsgraph_get()
lo = Vector((1e9,) * 3); hi = Vector((-1e9,) * 3)
for o in meshes:
    for c in o.evaluated_get(dg).bound_box:
        p = o.matrix_world @ Vector(c); lo = Vector(map(min, lo, p)); hi = Vector(map(max, hi, p))
height = hi.z - lo.z; mid = (lo + hi) / 2
key = bpy.data.lights.new('key', 'AREA'); key.energy = 400; key.size = 2
ko = bpy.data.objects.new('key', key); sc.collection.objects.link(ko)
ko.location = (mid.x - 2.0, mid.y + 3.0, hi.z + 1.0); ko.rotation_euler = (math.radians(55), 0, math.radians(215))
cam = bpy.data.cameras.new('cam'); co = bpy.data.objects.new('cam', cam); sc.collection.objects.link(co); sc.camera = co
cam.lens = 85
for name, ang in VIEWS:
    face = ang.endswith('f'); a = math.radians(float(ang.rstrip('f')))
    if face:
        tgt = Vector((mid.x, mid.y, hi.z - 0.13)); dist = 1.3
    else:
        tgt = Vector((mid.x, mid.y, lo.z + height * 0.5)); dist = height * 2.0 * (85 / cam.lens) * 1.55
    d = Vector((-math.sin(a), math.cos(a), 0))   # front = +Y
    co.location = tgt + d * dist
    co.rotation_euler = (d * -1).to_track_quat('-Z', 'Y').to_euler()
    sc.render.filepath = '%s_%s.png' % (OUT, name)
    bpy.ops.render.render(write_still=True)
    print('w3_render_ref:', sc.render.filepath, flush=True)
