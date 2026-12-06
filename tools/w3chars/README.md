# Witcher 3 characters and critters

Converts a W3 entity and appearance (uncooked depot, Blender 5.1 with the witcher3_tools add-on) into a
xenjk model pack. Each script's docstring gives its arguments.

People (JKA humanoid, stock animations):

1. `w3_export.py`: run in Blender. Imports, merges the armatures and bakes the textures.
2. `build_w3.py`: model.glm and joints.json (turned to face -Y, 37.5 u/m, fitted to the humanoid).
3. `tools/cloth/pipeline/skeleton/make_gla_np.py --smooth-loops 2`: the model's own GLA.
4. `twist_check.py`: hips vs shoulders against stock.
5. `make_pack.py`: the pack, with BC7 textures.

W3 job clips for a person (owner reviews every row before it goes in game): `w3_export.py --no-bake --anims <set>:<clips>
--anim-fps 20` into a separate dir (one per animation set), then `w3_clips.py` (appends them to the model's own GLA,
checks vertex error against W3's skinning, ground and seams, `--keep` extends an installed clips GLA with its rows kept,
`--want` picks each clip's set, `--pack` writes an override pack), then `clip_run.py` (in-game shots as map models) and
`clip_sheet.py`, or `job_sheet.py` (offline Blender sheets, one per job in play order).

Critters (their own skeleton and W3 clips): `w3_export.py --anims <set> --anim-fps 20`, then
`build_rig.py`, then `make_pack.py --critter`. Town animals (dog, cat, pig, horse) the same with
`build_rig.py --root models/players --ground --clips <list>` and `make_pack.py --critter --clips-pack <out>` (the
townsfolk layout and clips.frames table; the GLA beside the GLM, not in players/_humanoid). Checks without the game:
`rig_check.py` (the written GLM/GLA against W3's own skinning, facing, ground, loop seams; `twist_check.py` is for
humanoid GLAs) and `rig_sheet.py` (Blender clip sheet of the pack).

Checks: `w3_render_ref.py` (reference stills in Blender), `look_run.py` (in-game shots, 64-bit client,
localhost, muted), `contact_sheet.py`.

Held props (items the job trees put in hands): `w3_export.py` on each item `.w2ent` with an empty appearance
(`--emit-dark` for metals; a lone `.w2mesh` and `--keep-placeholders` for an item whose components the add-on cannot
read), then `make_props.py` (static MD3s in the slot bone's frame, 37.5 u/m, one pack), `w3_grips.py` (where the job
clips put r_weapon / l_weapon relative to the hand, native W3 frames) and `prop_sheet.py` (contact sheet read back
from the pack). The hand-bolt offset is inverse(H) . T_hand . turn180z . (N0 . grip), H the GLA hand bone or the
`*r_hand` tag frame (see make_props.py).
