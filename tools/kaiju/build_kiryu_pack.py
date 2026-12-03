#!/usr/bin/env python3
"""Build zz_kaiju_kiryu.pk3 for xenjk from the PS3 Millennium Mechagodzilla (Kiryu, Type-3) Collada model.

Produces:
  - models/players/kiryu/model.glm      (24,822-tri clean Kiryu: merged titanium body + glowing eyes + 4 bolts)
  - models/players/kiryu/model.gla      (7 procedural Kaiju clips on all 72 joints, native Ghoul2 -Y fwd / +X left / +Z up,
                                         matching bg_kaiju.h kaijuClipTable frame-for-frame, including lowered combat arms
                                         and articulating Absolute Zero chest doors during roar!)
  - models/players/kiryu/model_default.skin
  - models/players/kiryu/animation.cfg
  - models/players/kiryu/kiryu.png      (2048x2048 brushed titanium albedo baked with AO)
  - models/players/kiryu/kiryu_n.png    (2048x2048 normal map downsampled from 4K)
  - models/players/kiryu/kiryu_env.png  (256x256 metallic environment reflection map)
  - models/players/kiryu/kiryu_eye.png  (256x256 blazing golden-amber Kiryu eye visor texture)
  - shaders/kiryu.shader + shaders/kiryu.mtr
"""

import argparse
import math
import sys
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

import numpy as np
from PIL import Image
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # tools/
import xenjk_paths  # noqa: E402  (the game and local folders from any worktree)

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "cloth" / "pipeline" / "model"))
sys.path.insert(0, str(REPO_ROOT / "tools" / "cloth" / "pipeline" / "skeleton"))
import jka
import jkagla

KIRYU_SRC = xenjk_paths.movie_assets("PlayStation 3 - Godzilla - Kaiju - Millennium Mechagodzilla")
NS = {"c": "http://www.collada.org/2005/11/COLLADASchema"}

# Normalize Kiryu (62.37 DAE units tall) to 64.0 JKA base units -> at canon 35.0x = 2,240 u (~60.5 m!)
KAIJU_BASE_HEIGHT = 64.0

# Proper right-handed rotation (det=+1) from Collada Y_UP (+Z fwd, +X left, +Y up)
# into OpenJK Ghoul2 native model space (-Y fwd, +X left, +Z up)
T_DAE_TO_G2 = np.array([
    [1.0,  0.0,  0.0],
    [0.0,  0.0, -1.0],
    [0.0,  1.0,  0.0],
], dtype=np.float64)


def rot_axis(axis: np.ndarray, deg: float) -> np.ndarray:
    r = math.radians(deg)
    c, s = math.cos(r), math.sin(r)
    ax = np.asarray(axis, dtype=np.float64)
    ax = ax / (np.linalg.norm(ax) or 1.0)
    x, y, z = ax
    return np.array([
        [c + x*x*(1-c),   x*y*(1-c) - z*s, x*z*(1-c) + y*s],
        [y*x*(1-c) + z*s, c + y*y*(1-c),   y*z*(1-c) - x*s],
        [z*x*(1-c) - y*s, z*y*(1-c) + x*s, c + z*z*(1-c)],
    ], dtype=np.float64)


def rot_euler_g2(pitch_deg: float = 0.0, yaw_deg: float = 0.0, roll_deg: float = 0.0) -> np.ndarray:
    """Rotation in Ghoul2 space (-Y fwd, +X left, +Z up):
      pitch > 0 tilts nose/head UP (around -X axis)
      yaw   > 0 turns LEFT (CCW around +Z up axis)
      roll  > 0 lifts LEFT (+X) side UP / drops RIGHT (-X) side DOWN (around -Y fwd axis)
    """
    R = np.eye(3, dtype=np.float64)
    if abs(yaw_deg) > 1e-6:
        R = rot_axis([0.0, 0.0, 1.0], yaw_deg) @ R
    if abs(pitch_deg) > 1e-6:
        R = rot_axis([-1.0, 0.0, 0.0], pitch_deg) @ R
    if abs(roll_deg) > 1e-6:
        R = rot_axis([0.0, -1.0, 0.0], roll_deg) @ R
    return R


def build_textures(stage: Path):
    mdir = stage / "models" / "players" / "kiryu"
    mdir.mkdir(parents=True, exist_ok=True)

    col_path = next(KIRYU_SRC.rglob("pl11_color.png"))
    ao_path = next(KIRYU_SRC.rglob("pl11_ambient.png"))
    nrm_path = next(KIRYU_SRC.rglob("pl11_normal.png"))
    env_path = next(KIRYU_SRC.rglob("pl11_enva.png"))
    eye_path = next(KIRYU_SRC.rglob("pl11_eyecolor.png"))

    col_im = Image.open(col_path).convert("RGB")
    ao_im = Image.open(ao_path).convert("RGB").resize(col_im.size, Image.BICUBIC)
    col_arr = np.array(col_im, dtype=np.float32)
    ao_arr = np.array(ao_im, dtype=np.float32) / 255.0

    # Bake crisp gunmetal-titanium panel AO (58% strength) so armor plates stay rich & never blow out
    baked = np.clip(col_arr * (0.42 + 0.58 * ao_arr) * 0.94, 0, 255).astype(np.uint8)
    Image.fromarray(baked).save(mdir / "kiryu.png")

    # Downsample 4K mechanical normal map -> 2048 RGB
    nrm_im = Image.open(nrm_path).convert("RGB").resize((2048, 2048), Image.BICUBIC)
    nrm_im.save(mdir / "kiryu_n.png")

    # Subtle metallic titanium environment reflection map
    env_im = Image.open(env_path).convert("RGB")
    env_arr = np.clip(np.array(env_im, dtype=np.float32) * 0.30, 0, 255).astype(np.uint8)
    Image.fromarray(env_arr).save(mdir / "kiryu_env.png")

    # Glowing golden-amber Kiryu eye visor texture
    eye_im = Image.open(eye_path).convert("RGB")
    eye_arr = np.clip(np.array(eye_im, dtype=np.float32) * 1.35, 0, 255).astype(np.uint8)
    Image.fromarray(eye_arr).save(mdir / "kiryu_eye.png")

    print(f"Kiryu textures written: kiryu.png ({col_im.size[0]}x{col_im.size[1]}), kiryu_n.png (2048x2048), kiryu_env.png, kiryu_eye.png")


def make_bolt_surface(name: str, bone_i: int, origin_pt: np.ndarray, fwd_dir: np.ndarray, up_dir: np.ndarray):
    """Exact OpenJK Ghoul2 tag triangle (MDX_TAG_ORIGIN=2, SHORTEST=2 -> old_col0, LONGEST=0 -> old_col1)."""
    f = fwd_dir / (np.linalg.norm(fwd_dir) or 1.0)
    u = up_dir - np.dot(up_dir, f) * f
    u /= (np.linalg.norm(u) or 1.0)
    left = np.cross(u, f)
    v2 = origin_pt
    v0 = origin_pt + f * 1.0
    v1 = origin_pt + left * 2.0
    n = tuple(float(x) for x in u)
    verts = [
        {"co": tuple(float(x) for x in v0), "n": n, "uv": (1.0, 0.0), "w": [1.0], "b": [0]},
        {"co": tuple(float(x) for x in v1), "n": n, "uv": (0.0, 1.0), "w": [1.0], "b": [0]},
        {"co": tuple(float(x) for x in v2), "n": n, "uv": (0.0, 0.0), "w": [1.0], "b": [0]},
    ]
    return {
        "name": name,
        "flags": 1,
        "shader": "",
        "parent": 0,
        "verts": verts,
        "tris": [(0, 1, 2)],
        "brefs": [bone_i],
    }


def build_kiryu_glm_gla(stage: Path):
    dae_path = next(KIRYU_SRC.rglob("ch11_kiryu.dae"))
    root = ET.parse(dae_path).getroot()

    # 1. Parse skeleton hierarchy (72 joints) & INV_BIND_MATRIX from first skin
    first_skin = root.find(".//c:library_controllers/c:controller/c:skin", NS)
    skin_jnames = first_skin.find(".//c:Name_array", NS).text.split()
    inv_id = [i.attrib["source"].lstrip("#") for i in first_skin.findall("c:joints/c:input", NS) if i.attrib.get("semantic") == "INV_BIND_MATRIX"][0]
    inv_arr = [np.fromstring(s.find("c:float_array", NS).text, sep=" ").reshape(-1, 4, 4) for s in first_skin.findall("c:source", NS) if s.attrib["id"] == inv_id][0]
    bind_dae = {nm: np.linalg.inv(im) for nm, im in zip(skin_jnames, inv_arr)}

    joint_list = []
    def walk_joints(node, par_sid):
        sid = node.attrib.get("sid") or node.attrib.get("name") or node.attrib.get("id")
        nm = node.attrib.get("name", sid)
        if node.attrib.get("type") == "JOINT":
            joint_list.append((sid, nm, par_sid))
            par_sid = sid
        for ch in node.findall("c:node", NS):
            walk_joints(ch, par_sid)
    for sc in root.findall(".//c:visual_scene/c:node", NS):
        walk_joints(sc, None)

    bones = [{"sid": "__root__", "name": "model_root", "parent": -1}]
    sid_to_idx = {"__root__": 0}
    for sid, nm, par_sid in joint_list:
        idx = len(bones)
        sid_to_idx[sid] = idx
        bones.append({"sid": sid, "name": sid, "parent": 0 if par_sid is None else sid_to_idx[par_sid]})
    nb = len(bones)
    par = [b["parent"] for b in bones]
    kids = [[] for _ in range(nb)]
    for i, p in enumerate(par):
        if p >= 0:
            kids[p].append(i)

    # 2. Map every skinned mesh node -> (ctrl_id, is_eye)
    eff_img = {}
    for eff in root.findall(".//c:library_effects/c:effect", NS):
        init = eff.find(".//c:init_from", NS)
        eff_img[eff.attrib["id"]] = init.text if init is not None else ""
    mat_img = {}
    for m in root.findall(".//c:library_materials/c:material", NS):
        ie = m.find("c:instance_effect", NS)
        mat_img[m.attrib["id"]] = eff_img.get(ie.attrib["url"].lstrip("#"), "") if ie is not None else ""

    geom_map = {g.attrib["id"]: g for g in root.findall(".//c:library_geometries/c:geometry", NS)}
    ctrl_map = {c.attrib["id"]: c.find("c:skin", NS) for c in root.findall(".//c:library_controllers/c:controller", NS)}

    # Compute exact global Z bounds across all geometries
    z_min_raw, z_max_raw = 1e9, -1e9
    for g in geom_map.values():
        mesh = g.find("c:mesh", NS)
        pos_id = [i.attrib["source"].lstrip("#") for i in mesh.find("c:vertices", NS).findall("c:input", NS) if i.attrib["semantic"] == "POSITION"][0]
        fa = mesh.find(f"c:source[@id='{pos_id}']/c:float_array", NS)
        pts = np.fromstring(fa.text, sep=" ").reshape(-1, 3) @ T_DAE_TO_G2.T
        z_min_raw = min(z_min_raw, float(pts[:, 2].min()))
        z_max_raw = max(z_max_raw, float(pts[:, 2].max()))
    kaiju_scale = KAIJU_BASE_HEIGHT / (z_max_raw - z_min_raw)
    z_shift = -z_min_raw * kaiju_scale
    print(f"Kiryu normalization: rawZ=[{z_min_raw:.3f}, {z_max_raw:.3f}] -> scale={kaiju_scale:.5f} (64.0 u tall, feet Z=0)")

    # Build bind pose matrices Bd in Ghoul2 space
    Bd = np.zeros((nb, 4, 4), dtype=np.float64)
    Bd[0] = np.eye(4)
    for i in range(1, nb):
        sid = bones[i]["sid"]
        M_d = bind_dae[sid]
        M_g = np.eye(4, dtype=np.float64)
        M_g[:3, :3] = T_DAE_TO_G2 @ M_d[:3, :3]
        M_g[:3, 3] = (T_DAE_TO_G2 @ M_d[:3, 3]) * kaiju_scale + np.array([0.0, 0.0, z_shift])
        Bd[i] = M_g
    Bd_inv = np.linalg.inv(Bd)

    gla_bones = []
    for i, b in enumerate(bones):
        gla_bones.append({
            "name": b["name"],
            "flags": 0,
            "parent": b["parent"],
            "base": Bd[i, :3, :].copy(),
            "baseinv": Bd_inv[i, :3, :].copy(),
            "children": kids[i],
        })

    # Collect all 41 skinned controllers grouped by shader (body armor vs glowing eyes)
    body_ctrls, eye_ctrls = [], []
    vs = root.find(".//c:library_visual_scenes/c:visual_scene", NS)
    for n in vs.findall("c:node", NS):
        ic = n.find("c:instance_controller", NS)
        if ic is None:
            continue
        cid = ic.attrib["url"].lstrip("#")
        ims = [im.attrib.get("target", "").lstrip("#") for im in ic.findall(".//c:instance_material", NS)]
        is_eye = any(mat_img.get(t, "") == "ID3" for t in ims)
        if is_eye:
            eye_ctrls.append(cid)
        else:
            body_ctrls.append(cid)
    print(f"Grouped controllers: {len(body_ctrls)} body armor + {len(eye_ctrls)} eye visor")

    def extract_group(ctrl_ids):
        all_verts = []
        all_tris = []
        for cid in ctrl_ids:
            sk = ctrl_map[cid]
            gid = sk.attrib["source"].lstrip("#")
            g = geom_map[gid]
            mesh = g.find("c:mesh", NS)
            srcs = {s.attrib["id"]: np.fromstring(s.find("c:float_array", NS).text, sep=" ")
                    for s in mesh.findall("c:source", NS) if s.find("c:float_array", NS) is not None}

            pos_id = [i.attrib["source"].lstrip("#") for i in mesh.find("c:vertices", NS).findall("c:input", NS) if i.attrib["semantic"] == "POSITION"][0]
            P_raw = srcs[pos_id].reshape(-1, 3)
            P_g2 = (P_raw @ T_DAE_TO_G2.T) * kaiju_scale
            P_g2[:, 2] += z_shift

            # Skin weights
            sk_jnames = sk.find(".//c:Name_array", NS).text.split()
            w_id = [i.attrib["source"].lstrip("#") for i in sk.findall("c:vertex_weights/c:input", NS) if i.attrib["semantic"] == "WEIGHT"][0]
            w_arr = [np.fromstring(s.find("c:float_array", NS).text, sep=" ") for s in sk.findall("c:source", NS) if s.attrib["id"] == w_id][0]
            vcount = np.fromstring(sk.find("c:vertex_weights/c:vcount", NS).text, sep=" ", dtype=np.int64)
            vdata = np.fromstring(sk.find("c:vertex_weights/c:v", NS).text, sep=" ", dtype=np.int64)

            v_infs = []
            off = 0
            for vc in vcount:
                pairs = []
                for k in range(vc):
                    ji = int(vdata[off + 2 * k])
                    wi = int(vdata[off + 2 * k + 1])
                    wt = float(w_arr[wi])
                    if wt > 1e-5 and 0 <= ji < len(sk_jnames):
                        bidx = sid_to_idx[sk_jnames[ji]]
                        pairs.append((wt, bidx))
                off += 2 * vc
                pairs.sort(reverse=True)
                pairs = pairs[:4]
                if not pairs:
                    pairs = [(1.0, 1)]
                tot = sum(wt for wt, _ in pairs)
                pairs = [(wt / tot, bi) for wt, bi in pairs]
                v_infs.append(pairs)

            tris_el = mesh.find("c:triangles", NS)
            inputs = tris_el.findall("c:input", NS)
            stride = max(int(i.attrib["offset"]) for i in inputs) + 1
            off_v = [int(i.attrib["offset"]) for i in inputs if i.attrib["semantic"] == "VERTEX"][0]
            n_els = [i for i in inputs if i.attrib["semantic"] == "NORMAL"]
            uv_els = [i for i in inputs if i.attrib["semantic"] == "TEXCOORD"]
            off_n = int(n_els[0].attrib["offset"]) if n_els else -1
            off_uv = int(uv_els[0].attrib["offset"]) if uv_els else -1
            N_g2 = (srcs[n_els[0].attrib["source"].lstrip("#")].reshape(-1, 3) @ T_DAE_TO_G2.T) if n_els else None
            UV = srcs[uv_els[0].attrib["source"].lstrip("#")].reshape(-1, 2) if uv_els else None

            p_idx = np.fromstring(tris_el.find("c:p", NS).text, sep=" ", dtype=np.int64).reshape(-1, stride)
            vert_cache = {}
            for ti in range(0, len(p_idx), 3):
                tri_v = []
                for corner in (0, 2, 1):  # reverse winding for OpenJK Ghoul2 front-face!
                    row = p_idx[ti + corner]
                    vi = int(row[off_v])
                    ni = int(row[off_n]) if off_n >= 0 else -1
                    ui = int(row[off_uv]) if off_uv >= 0 else -1
                    key = (vi, ni, ui)
                    if key not in vert_cache:
                        co = tuple(float(x) for x in P_g2[vi])
                        if N_g2 is not None and ni >= 0:
                            nv = N_g2[ni]
                            nl = float(np.linalg.norm(nv)) or 1.0
                            nrm = (float(nv[0] / nl), float(nv[1] / nl), float(nv[2] / nl))
                        else:
                            nrm = (0.0, -1.0, 0.0)
                        if UV is not None and ui >= 0:
                            uv = (float(UV[ui, 0]), float(1.0 - UV[ui, 1]))
                        else:
                            uv = (0.0, 0.0)
                        infs = v_infs[vi]
                        vert_cache[key] = len(all_verts)
                        all_verts.append({
                            "co": co,
                            "n": nrm,
                            "uv": uv,
                            "w": [wt for wt, _ in infs],
                            "gb": [bi for _, bi in infs],
                        })
                    tri_v.append(vert_cache[key])
                if tri_v[0] != tri_v[1] and tri_v[1] != tri_v[2] and tri_v[0] != tri_v[2]:
                    all_tris.append(tuple(tri_v))
        return all_verts, all_tris

    surfaces = []
    total_tris = 0
    MAX_V, MAX_T, MAX_B = 900, 1800, 26

    for prefix, shader, cids in [
        ("kiryu", "models/players/kiryu/kiryu", body_ctrls),
        ("eye", "models/players/kiryu/kiryu_eye", eye_ctrls),
    ]:
        verts, tris = extract_group(cids)
        # Spatial/bone-sorted splitting so each Ghoul2 surface stays <= 900 verts, 1800 tris, 26 bones!
        tri_keys = []
        for idx, (a, b, c) in enumerate(tris):
            dom_b = verts[a]["gb"][0]
            cz = (verts[a]["co"][2] + verts[b]["co"][2] + verts[c]["co"][2]) / 3.0
            tri_keys.append((dom_b, cz, idx))
        tri_keys.sort()

        chunks = []
        cur_tris, cur_vset, cur_bset = [], set(), set()
        for _, _, tidx in tri_keys:
            tri = tris[tidx]
            new_vs = [v for v in tri if v not in cur_vset]
            new_bs = set()
            for v in tri:
                for bi in verts[v]["gb"]:
                    if bi not in cur_bset:
                        new_bs.add(bi)
            if cur_tris and (
                len(cur_vset) + len(new_vs) > MAX_V
                or len(cur_tris) + 1 > MAX_T
                or len(cur_bset) + len(new_bs) > MAX_B
            ):
                chunks.append((cur_tris, sorted(cur_bset)))
                cur_tris, cur_vset, cur_bset = [], set(), set()
            cur_tris.append(tri)
            for v in tri:
                cur_vset.add(v)
                for bi in verts[v]["gb"]:
                    cur_bset.add(bi)
        if cur_tris:
            chunks.append((cur_tris, sorted(cur_bset)))

        for ci, (ctris, brefs) in enumerate(chunks):
            bmap = {gb: li for li, gb in enumerate(brefs)}
            vmap = {}
            sverts = []
            stris = []
            for a, b, c in ctris:
                nt = []
                for gv in (a, b, c):
                    if gv not in vmap:
                        v = verts[gv]
                        vmap[gv] = len(sverts)
                        sverts.append({
                            "co": v["co"],
                            "n": v["n"],
                            "uv": v["uv"],
                            "w": v["w"],
                            "b": [bmap[bi] for bi in v["gb"]],
                        })
                    nt.append(vmap[gv])
                stris.append(tuple(nt))
            sname = f"{prefix}_{ci:02d}" if len(chunks) > 1 else prefix
            surfaces.append({
                "name": sname,
                "flags": 0,
                "shader": shader,
                "parent": -1 if len(surfaces) == 0 else 0,
                "verts": sverts,
                "tris": stris,
                "brefs": brefs,
            })
            total_tris += len(stris)

    print(f"Kiryu GLM surfaces: {len(surfaces)} body/eye surfaces, {total_tris} total tris")

    # 3. Add 4 exact Ghoul2 bolts matching Gojira (*mouth, *chest, *tail_mid, *tail_tip)
    surfaces.append(make_bolt_surface(
        "*mouth", sid_to_idx["joint68"],
        Bd[sid_to_idx["joint68"], :3, 3] + np.array([0.0, -4.5, -1.0]),
        fwd_dir=np.array([0.0, -1.0, 0.0]),
        up_dir=np.array([0.0, 0.0, 1.0]),
    ))
    surfaces.append(make_bolt_surface(
        "*chest", sid_to_idx["joint31"],
        Bd[sid_to_idx["joint31"], :3, 3] + np.array([0.0, -6.5, 0.0]),
        fwd_dir=np.array([0.0, -1.0, 0.0]),
        up_dir=np.array([0.0, 0.0, 1.0]),
    ))
    surfaces.append(make_bolt_surface(
        "*tail_mid", sid_to_idx["joint7"],
        Bd[sid_to_idx["joint7"], :3, 3],
        fwd_dir=np.array([0.0, 1.0, 0.0]),
        up_dir=np.array([0.0, 0.0, 1.0]),
    ))
    surfaces.append(make_bolt_surface(
        "*tail_tip", sid_to_idx["joint13"],
        Bd[sid_to_idx["joint13"], :3, 3],
        fwd_dir=np.array([0.0, 1.0, 0.0]),
        up_dir=np.array([0.0, 0.0, 1.0]),
    ))

    # 4. Procedural Hierarchical FK Animator for all 72 joints!
    L_rest = np.empty_like(Bd)
    for i in range(nb):
        L_rest[i] = Bd[i] if par[i] < 0 else Bd_inv[par[i]] @ Bd[i]

    def eval_pose(rot_deltas: dict, root_shift: np.ndarray = None) -> np.ndarray:
        G = np.empty_like(Bd)
        for i in range(nb):
            sid = bones[i]["sid"]
            if par[i] < 0:
                M = Bd[i].copy()
                if root_shift is not None:
                    M[:3, 3] += root_shift
                G[i] = M
            else:
                M_loc = L_rest[i].copy()
                if sid in rot_deltas:
                    p_d, y_d, r_d = rot_deltas[sid]
                    R_g2 = rot_euler_g2(p_d, y_d, r_d)
                    Rb = Bd[i, :3, :3]
                    R_loc = Rb.T @ R_g2 @ Rb
                    M_loc[:3, :3] = M_loc[:3, :3] @ R_loc
                G[i] = G[par[i]] @ M_loc
        return G

    tail_chain = [f"joint{k}" for k in range(2, 14)]  # 12 tail joints!

    def combat_arms(flex: float = 0.0) -> dict:
        """Convert Kiryu's T-pose arms into an intimidating Mechagodzilla combat guard (never flat T-pose!).
        flex in [0..1] raises both armored forearms & claws into a menacing mecha-roar power stance."""
        return {
            # Left shoulder + upper arm (+X): roll < 0 lowers cleanly down from T-pose; yaw < 0 swings forward (-Y)
            "joint49": (4.0 + 6.0 * flex, -14.0 + 4.0 * flex, -34.0 + 12.0 * flex),
            "joint51": (8.0 + 10.0 * flex, -24.0 + 6.0 * flex, -26.0 + 10.0 * flex),
            "joint52": (24.0 + 22.0 * flex, -52.0 - 12.0 * flex, 0.0),
            "joint53": (12.0 + 8.0 * flex, -12.0, 0.0),
            # Right shoulder + upper arm (-X): roll > 0 lowers cleanly down; yaw > 0 swings forward (-Y)
            "joint33": (4.0 + 6.0 * flex, +14.0 - 4.0 * flex, +34.0 - 12.0 * flex),
            "joint35": (8.0 + 10.0 * flex, +24.0 - 6.0 * flex, +26.0 - 10.0 * flex),
            "joint36": (24.0 + 22.0 * flex, +52.0 + 12.0 * flex, 0.0),
            "joint37": (12.0 + 8.0 * flex, +12.0, 0.0),
        }

    def make_idle_frame(t: float) -> np.ndarray:
        """Combat-ready Mechagodzilla stance: arms lowered & clawed forward, head scanning, mechanical S-tail sway!"""
        s1 = math.sin(2.0 * math.pi * t)
        c1 = math.cos(2.0 * math.pi * t)
        rd = combat_arms(flex=0.08 + 0.08 * s1)
        rd.update({
            "joint28": (-2.0 + 1.4 * s1, 2.0 * c1, 0.0),
            "joint30": (2.5 + 1.6 * s1, 2.5 * c1, 0.0),
            "joint64": (2.0 - 1.2 * s1, 4.0 * c1, 0.0),
            "joint66": (1.5 - 1.0 * s1, 3.0 * c1, 0.0),
            "joint68": (-3.0 + 1.5 * s1, 4.5 * c1, 1.0 * s1),
            "joint69": (-5.0 - 4.0 * (0.5 + 0.5 * s1), 0.0, 0.0),
        })
        for k, js in enumerate(tail_chain):
            phase = 2.0 * math.pi * t - k * 0.38
            base_curl = -6.0 if k < 6 else +5.0
            sway = (2.2 + 0.4 * k) * math.sin(phase)
            rd[js] = (0.8 * math.cos(phase * 0.5) if k >= 3 else 0.0, base_curl + sway, 0.0)
        return eval_pose(rd, np.array([0.0, 0.0, 0.35 * s1]))

    def make_tail_block_frame(t: float) -> np.ndarray:
        """Wide combat roadblock pose with tail sweeping sharply across the street."""
        s1 = math.sin(2.0 * math.pi * t)
        c1 = math.cos(2.0 * math.pi * t)
        rd = combat_arms(flex=0.18 + 0.10 * s1)
        rd.update({
            "joint28": (-4.0 + 1.8 * s1, -6.0 + 2.5 * c1, 0.0),
            "joint30": (3.0 + 1.8 * s1, 6.0 + 2.5 * c1, 0.0),
            "joint64": (3.0, 8.0 + 3.0 * c1, 0.0),
            "joint68": (-4.0 + 1.5 * s1, 8.0 + 4.0 * c1, 0.0),
            "joint69": (-10.0 - 5.0 * (0.5 + 0.5 * s1), 0.0, 0.0),
        })
        for k, js in enumerate(tail_chain):
            phase = 2.0 * math.pi * t - k * 0.35
            base_yaw = -10.5 if k < 8 else -4.0
            sway = (1.6 + 0.35 * k) * math.sin(phase)
            rd[js] = (0.5 if k == 0 else 0.0, base_yaw + sway, 0.0)
        return eval_pose(rd, np.array([0.0, 0.0, 0.4 * s1]))

    def make_roar_frame(t: float) -> np.ndarray:
        """Absolute Zero Cannon Charge + Mechanical Roar: chest armor doors swing open, jaw opens 36 deg, arms flex fierce!"""
        if t < 0.22:
            env = math.sin((t / 0.22) * math.pi * 0.5)
        elif t < 0.72:
            env = 1.0 + 0.06 * math.sin((t - 0.22) / 0.50 * 8.0 * math.pi)
        else:
            env = math.cos(((t - 0.72) / 0.28) * math.pi * 0.5)
        trem = math.sin(t * 24.0 * math.pi) * max(0.0, env - 0.4)
        rd = combat_arms(flex=0.85 * env)
        rd.update({
            "joint28": (5.0 * env, 0.0, 0.0),
            "joint30": (7.0 * env, 2.0 * trem, 0.0),
            "joint64": (10.0 * env, 2.5 * trem, 0.0),
            "joint66": (11.0 * env, 0.0, 0.0),
            "joint68": (8.0 * env, 3.0 * trem, 1.5 * trem),
            "joint69": (-36.0 * env - 2.5 * trem, 0.0, 0.0),
            # Swing Kiryu's iconic 3 Absolute Zero chest armor doors wide open!
            "joint72": (0.0, +58.0 * env, 0.0),
            "joint71": (0.0, -58.0 * env, 0.0),
            "joint70": (-52.0 * env, 0.0, 0.0),
        })
        for k, js in enumerate(tail_chain):
            whip = math.sin(t * 4.0 * math.pi - k * 0.45) * (4.5 + 0.6 * k) * env
            rd[js] = (1.5 * env if k < 4 else 0.0, -4.0 + whip, 0.0)
        return eval_pose(rd, np.array([0.0, 0.0, 1.0 * env]))

    def make_tail_whip_frame(t: float) -> np.ndarray:
        s = math.sin(2.0 * math.pi * t)
        rd = combat_arms(flex=0.45 * abs(s))
        rd.update({
            "joint28": (-3.0, 16.0 * s, 0.0),
            "joint30": (3.0, -12.0 * s, 0.0),
            "joint68": (0.0, -10.0 * s, 0.0),
            "joint69": (-16.0 * abs(s), 0.0, 0.0),
        })
        for k, js in enumerate(tail_chain):
            lag = math.sin(2.0 * math.pi * t - k * 0.28)
            rd[js] = (1.2 * abs(lag) if k > 2 else 0.0, 13.0 * lag, 0.0)
        return eval_pose(rd)

    def make_stagger_frame(t: float) -> np.ndarray:
        env = math.sin(t * math.pi)
        rd = combat_arms(flex=0.95 * env)
        rd.update({
            "joint28": (9.0 * env, -10.0 * env, 4.0 * env),
            "joint30": (11.0 * env, -9.0 * env, 5.0 * env),
            "joint64": (12.0 * env, -7.0 * env, 0.0),
            "joint68": (14.0 * env, -9.0 * env, 6.0 * env),
            "joint69": (-28.0 * env, 0.0, 0.0),
        })
        for k, js in enumerate(tail_chain):
            rd[js] = (1.5 * env if k < 5 else 0.0, -5.0 + 7.0 * math.sin(t * 2.0 * math.pi - k * 0.35), 0.0)
        return eval_pose(rd, np.array([0.0, 2.2 * env, 0.0]))

    def make_impaled_frame(t: float) -> np.ndarray:
        s = math.sin(2.0 * math.pi * t)
        rd = {
            "joint28": (-8.0, 0.0, 2.0 * s),
            "joint30": (-10.0, 0.0, 2.0 * s),
            "joint64": (-12.0, 2.5 * s, 0.0),
            "joint68": (-14.0 + 2.0 * s, 3.0 * s, 4.0),
            "joint69": (-22.0 - 3.0 * s, 0.0, 0.0),
            "joint49": (-8.0, -6.0, -45.0),
            "joint51": (-8.0, -8.0, -32.0 + 2.0 * s),
            "joint52": (6.0, -10.0, 0.0),
            "joint33": (-8.0, +6.0, +45.0),
            "joint35": (-8.0, +8.0, +32.0 - 2.0 * s),
            "joint36": (6.0, +10.0, 0.0),
            "joint21": (-10.0, 0.0, 3.0),
            "joint14": (-10.0, 0.0, -3.0),
        }
        for k, js in enumerate(tail_chain):
            rd[js] = (-7.0 if k < 6 else -2.5, 2.0 * math.sin(2.0 * math.pi * t - k * 0.4), 0.0)
        return eval_pose(rd)

    def make_dead_frame(t: float) -> np.ndarray:
        e = min(1.0, t * 1.25)
        e = e * e * (3.0 - 2.0 * e)
        rd = combat_arms(flex=0.0)
        rd.update({
            "joint1": (-62.0 * e, 0.0, 14.0 * e),
            "joint64": (-14.0 * e, 0.0, 0.0),
            "joint69": (-24.0 * e, 0.0, 0.0),
        })
        for k, js in enumerate(tail_chain):
            rd[js] = (3.0 * e if k < 5 else 0.0, -5.0 * e, 0.0)
        return eval_pose(rd, np.array([0.0, 0.0, -14.0 * e]))

    # Exact same clip frame ranges as Heisei Gojira (bg_kaiju.h kaijuClipTable)!

    # --- walk and breath (appended after DEAD so the earlier frame ranges stay put; bg_kaiju.h kaijuClipTable) ---
    # The leg pitch that swings a foot forward (-Y) depends on how the rig's bones are oriented: measure it here.
    def _fwd_sign(hip: str, ankle: str) -> float:
        G = eval_pose({hip: (20.0, 0.0, 0.0)})
        return 1.0 if G[sid_to_idx[ankle], 1, 3] < Bd[sid_to_idx[ankle], 1, 3] else -1.0

    LEGS = [("joint21", "joint22", "joint24", 0.25), ("joint14", "joint15", "joint17", 0.75)]  # (hip, knee, ankle, plant phase): +X (left) leg plants at 1/4, -X (right) at 3/4
    FWD = {hip: _fwd_sign(hip, ankle) for hip, knee, ankle, plant in LEGS}

    def walk_legs(rd: dict, t: float, swing: float = 18.0, lift: float = 34.0):
        for hip, knee, ankle, plant in LEGS:
            ph = 2.0 * math.pi * (t - plant + 0.25)  # sin = 1 (forward-most) at the plant
            fs = FWD[hip]
            h = swing * math.sin(ph)
            k = lift * max(0.0, math.cos(ph)) ** 1.4  # the knee folds while the leg swings forward
            rd[hip] = (fs * h, 0.0, 0.0)
            rd[knee] = (-fs * k, 0.0, 0.0)
            rd[ankle] = (-fs * (h - k) * 0.7, 0.0, 0.0)

    def make_walk_frame(t: float) -> np.ndarray:
        """Heavy giant's stride: legs plant at 1/4 and 3/4, the body dips at each plant and leans onto the new foot."""
        s1 = math.sin(2.0 * math.pi * t)
        c2 = math.cos(4.0 * math.pi * t)
        rd = combat_arms(flex=0.12 + 0.06 * c2)
        rd.update({
            "joint28": (-1.5, 4.0 * s1, 0.0),
            "joint30": (1.5 + 1.0 * c2, -3.0 * s1, 0.0),
            "joint64": (1.5, 2.0 * s1, 0.0),
            "joint68": (-3.0 + 1.5 * c2, 3.0 * s1, 0.0),
            "joint69": (-4.0, 0.0, 0.0),
        })
        walk_legs(rd, t)
        for k, js in enumerate(tail_chain):
            phase = 2.0 * math.pi * t - k * 0.35
            rd[js] = (0.6 if k < 4 else 0.0, (2.5 + 0.55 * k) * math.sin(phase) + (-3.0 if k < 6 else 2.0), 0.0)
        return eval_pose(rd, np.array([0.9 * math.sin(2.0 * math.pi * (t - 0.1)), 0.0, 0.5 * c2 - 0.2]))

    def make_breath_frame(t: float) -> np.ndarray:
        """Charge (0..0.26), lean in and fire (0.26..0.86), recover."""
        if t < 0.26:
            env, fire = math.sin((t / 0.26) * math.pi * 0.5) * 0.5, 0.0
        elif t < 0.86:
            env, fire = 0.5, min(1.0, (t - 0.26) / 0.08)
        else:
            env = 0.5 * math.cos(((t - 0.86) / 0.14) * math.pi * 0.5)
            fire = env * 2.0
        trem = math.sin(t * 30.0 * math.pi) * fire
        rd = combat_arms(flex=0.85 * env + 0.3 * fire)
        rd.update({
            "joint28": (4.0 * env - 6.0 * fire, 0.0, 0.0),
            "joint30": (5.0 * env - 4.0 * fire, 1.5 * trem, 0.0),
            "joint64": (6.0 * env - 4.0 * fire, 0.0, 0.0),
            "joint68": (4.0 * env - 3.0 * fire, 2.0 * trem, 0.0),
            "joint69": (-12.0 * env - 4.0 * fire, 0.0, 0.0),
            # the Absolute Zero cannon: chest doors open for the shot
            "joint72": (0.0, +58.0 * min(1.0, 2.0 * env + fire), 0.0),
            "joint71": (0.0, -58.0 * min(1.0, 2.0 * env + fire), 0.0),
            "joint70": (-52.0 * min(1.0, 2.0 * env + fire), 0.0, 0.0),
        })
        for k, js in enumerate(tail_chain):
            rd[js] = (2.0 * fire if k < 5 else 0.0, -4.0 + 3.0 * math.sin(t * 6.0 * math.pi - k * 0.4) * (0.3 + env), 0.0)
        return eval_pose(rd, np.array([0.0, -1.5 * fire, 0.4 * env]))

    for _hip in FWD:
        print(f"  walk: {_hip} swings forward with pitch sign {FWD[_hip]:+.0f}")

    clip_defs = [
        ("KAIJU_ANIM_IDLE",       60, True,  24, make_idle_frame),
        ("KAIJU_ANIM_TAIL_BLOCK", 60, True,  24, make_tail_block_frame),
        ("KAIJU_ANIM_ROAR",       60, False, 28, make_roar_frame),
        ("KAIJU_ANIM_TAIL_WHIP",  40, False, 30, make_tail_whip_frame),
        ("KAIJU_ANIM_STAGGER",    36, False, 30, make_stagger_frame),
        ("KAIJU_ANIM_IMPALED",    40, True,  20, make_impaled_frame),
        ("KAIJU_ANIM_DEAD",       30, False, 24, make_dead_frame),
        ("KAIJU_ANIM_WALK",       48, True,  12, make_walk_frame),
        ("KAIJU_ANIM_BREATH",     60, False, 24, make_breath_frame),
    ]

    all_G = [Bd.copy()]
    anim_table = {"KAIJU_ANIM_REST": (0, 1, -1, 30)}
    for cname, nfr, is_loop, fps, fn in clip_defs:
        sfr = len(all_G)
        for f in range(nfr):
            t = f / float(nfr) if is_loop else (f / float(max(1, nfr - 1)))
            all_G.append(fn(t))
        anim_table[cname] = (sfr, nfr, 0 if is_loop else -1, fps)
        print(f"  {cname:22s}: frames [{sfr:3d}..{sfr + nfr - 1:3d}] ({nfr:2d}f, loop={is_loop}, fps={fps})")

    G_all = np.stack(all_G, axis=0)
    n_total = len(G_all)

    F = G_all @ Bd_inv[None, :, :, :]
    Fi = np.linalg.inv(F)
    A = np.empty_like(F)
    for i in range(nb):
        A[:, i] = F[:, i] if par[i] < 0 else Fi[:, par[i]] @ F[:, i]

    flat_pool = jkagla.encode(A[:, :, :3, :].reshape(-1, 3, 4))
    uniq_pool, inv_idx = np.unique(flat_pool, axis=0, return_inverse=True)
    idx_mat = inv_idx.reshape(n_total, nb).astype(np.int64)

    mdir = stage / "models" / "players" / "kiryu"
    mdir.mkdir(parents=True, exist_ok=True)
    gla_rel = "models/players/kiryu/model"
    gla_bytes = jkagla.write(str(mdir / "model.gla"), gla_rel, 1.0, gla_bones, idx_mat, uniq_pool)
    glm_bytes = jka.write_glm(str(mdir / "model.glm"), "models/players/kiryu/model.glm", gla_rel, nb, surfaces)
    print(f"Kiryu GLM ({glm_bytes // 1024} KB) + GLA ({gla_bytes // 1024} KB, {n_total} frames, {len(uniq_pool)} pool mats) written!")

    skin_lines = [f"{s['name']},{s['shader']}" for s in surfaces if s["flags"] == 0]
    (mdir / "model_default.skin").write_text("\n".join(skin_lines) + "\n", encoding="utf-8")

    cfg_lines = ["// Millennium Mechagodzilla (Kiryu) animation.cfg (auto-generated by tools/kaiju/build_kiryu_pack.py)"]
    for k, (sf, nf, lp, fps) in anim_table.items():
        cfg_lines.append(f"//   {k:22s} start={sf:3d} count={nf:2d} loop={lp:2d} fps={fps}")
    cfg_lines.append(f"BOTH_STAND1\t{anim_table['KAIJU_ANIM_IDLE'][0]}\t{anim_table['KAIJU_ANIM_IDLE'][1]}\t0\t24")
    (mdir / "animation.cfg").write_text("\n".join(cfg_lines) + "\n", encoding="utf-8")


def write_shaders(stage: Path):
    sdir = stage / "shaders"
    sdir.mkdir(parents=True, exist_ok=True)
    shader_txt = """// Millennium Mechagodzilla (Kiryu / Type-3) shaders: brushed titanium PBR + subtle metallic sheen + glowing eyes

models/players/kiryu/kiryu
{
	q3map_nolightmap
	{
		map models/players/kiryu/kiryu.png
		normalMap models/players/kiryu/kiryu_n.png
		rgbGen lightingDiffuse
	}
	{
		map models/players/kiryu/kiryu_env.png
		blendFunc GL_ONE GL_ONE
		tcGen environment
		rgbGen const ( 0.16 0.18 0.21 )
	}
}

models/players/kiryu/kiryu_eye
{
	q3map_nolightmap
	{
		map models/players/kiryu/kiryu_eye.png
		rgbGen lightingDiffuse
	}
	{
		map models/players/kiryu/kiryu_eye.png
		blendFunc GL_ONE GL_ONE
		rgbGen const ( 0.95 0.65 0.12 )
	}
}
"""
    (sdir / "kiryu.shader").write_text(shader_txt, encoding="utf-8")
    (sdir / "kiryu.mtr").write_text(shader_txt, encoding="utf-8")
    print("Shaders written: shaders/kiryu.shader + shaders/kiryu.mtr")


def pack_pk3(stage: Path, pk3_out: Path):
    pk3_out.parent.mkdir(parents=True, exist_ok=True)
    files = sorted(p for p in stage.rglob("*") if p.is_file())
    with zipfile.ZipFile(pk3_out, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
        for f in files:
            zf.write(f, f.relative_to(stage).as_posix())
    print(f"Packed {len(files)} files -> {pk3_out} ({pk3_out.stat().st_size // 1024} KB)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", default=str(REPO_ROOT.parent / "kaiju-pack" / "stage-kiryu"))
    ap.add_argument("--pk3", default=str(REPO_ROOT.parent / "kaiju-pack" / "zz_kaiju_kiryu.pk3"))
    args = ap.parse_args()

    stage = Path(args.stage)
    stage.mkdir(parents=True, exist_ok=True)
    build_textures(stage)
    build_kiryu_glm_gla(stage)
    write_shaders(stage)
    pack_pk3(stage, Path(args.pk3))


if __name__ == "__main__":
    main()
