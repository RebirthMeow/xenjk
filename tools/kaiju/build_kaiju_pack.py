#!/usr/bin/env python3
"""Build zz_kaiju_heisei.pk3 for xenjk from the PS3 Heisei Godzilla Collada model (ch01a_00.dae).

Produces:
  - models/players/gojira/model.glm      (27,507-tri clean Heisei Gojira: body + 3 dorsal fin rows + eyes + 4 bolts)
  - models/players/gojira/model.gla      (7 procedural Kaiju clips on all 66 joints, native Ghoul2 -Y fwd / +X left / +Z up)
  - models/players/gojira/model_default.skin
  - models/players/gojira/animation.cfg
  - models/players/gojira/gojira.png     (2048x2048 albedo baked with crisp AO)
  - models/players/gojira/gojira_n.png   (2048x2048 normal map downsampled cleanly from 4K normal)
  - models/players/gojira/gojira_eye.png (256x256 glossy Kaiju eye texture)
  - models/players/gojira/gojira_fins_glow.png (atomic blue emissive glow mask for dorsal plates!)
  - shaders/gojira.shader + shaders/gojira.mtr (PBR normalMap + dorsal fin glow shaders)
"""

import argparse
import math
import struct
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

GOJIRA_SRC = xenjk_paths.movie_assets("PlayStation 3 - Godzilla - Playable Characters - Heisei Godzilla")
NS = {"c": "http://www.collada.org/2005/11/COLLADASchema"}

# Normalize Heisei Godzilla (50.6 DAE units tall) to 64.0 JKA base units (at scale=8.0 -> 512 u tall!)
KAIJU_BASE_HEIGHT = 64.0

# Proper right-handed rotation (det=+1) from Collada Y_UP (+Z fwd, +X left, +Y up)
# into OpenJK Ghoul2 native model space (-Y fwd, +X left, +Z up) — Ghoul2's RootMatrix identityMatrix
# automatically rotates -Y -> +X world forward and +X -> +Y world left at runtime!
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
      pitch > 0 tilts nose/head UP (around +X left axis)
      yaw   > 0 turns LEFT (CCW around +Z up axis)
      roll  > 0 tilts RIGHT side down (around -Y fwd axis)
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
    mdir = stage / "models" / "players" / "gojira"
    mdir.mkdir(parents=True, exist_ok=True)

    col_path = next(GOJIRA_SRC.rglob("pl01_color.png"))
    ao_path = next(GOJIRA_SRC.rglob("pl01_ambient.png"))
    nrm_path = next(GOJIRA_SRC.rglob("pl01_normal.png"))
    eye_path = next(GOJIRA_SRC.rglob("pl01_eye.png"))

    col_im = Image.open(col_path).convert("RGB")
    ao_im = Image.open(ao_path).convert("RGB").resize(col_im.size, Image.BICUBIC)
    col_arr = np.array(col_im, dtype=np.float32)
    ao_arr = np.array(ao_im, dtype=np.float32) / 255.0

    # Bake gentle AO (55% strength) so scales pop crisply without crushing dark charcoal shadows
    baked = np.clip(col_arr * (0.45 + 0.55 * ao_arr) * 1.12, 0, 255).astype(np.uint8)
    Image.fromarray(baked).save(mdir / "gojira.png")

    # Downsample 4096 normal map -> 2048 RGB for fast load + sharp PBR scale relief
    nrm_im = Image.open(nrm_path).convert("RGB").resize((2048, 2048), Image.BICUBIC)
    nrm_im.save(mdir / "gojira_n.png")

    # Bright atomic-blue dorsal fin glow texture (modulated by shader on the 3 separate dorsal fin meshes!)
    lum = np.mean(col_arr, axis=2) / 255.0
    ridge = np.clip((lum - 0.14) / 0.42, 0.0, 1.0) ** 1.35
    glow = np.zeros_like(col_arr)
    glow[..., 0] = ridge * 60.0
    glow[..., 1] = ridge * 175.0
    glow[..., 2] = ridge * 255.0
    Image.fromarray(np.clip(glow, 0, 255).astype(np.uint8)).resize((1024, 1024), Image.BICUBIC).save(mdir / "gojira_fins_glow.png")

    # Eye texture (bright golden-amber Kaiju iris)
    eye_im = Image.open(eye_path).convert("RGB")
    eye_arr = np.clip(np.array(eye_im, dtype=np.float32) * 1.25, 0, 255).astype(np.uint8)
    Image.fromarray(eye_arr).save(mdir / "gojira_eye.png")

    print(f"Gojira textures written: gojira.png ({col_im.size[0]}x{col_im.size[1]}), gojira_n.png (2048x2048), gojira_fins_glow.png, gojira_eye.png")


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


def build_gojira_glm_gla(stage: Path):
    dae_path = next(GOJIRA_SRC.rglob("ch01a_00.dae"))
    root = ET.parse(dae_path).getroot()

    # 1. Parse skeleton hierarchy (66 joints) & INV_BIND_MATRIX from first skin
    first_skin = root.find(".//c:library_controllers/c:controller/c:skin", NS)
    skin_jnames = first_skin.find(".//c:Name_array", NS).text.split()
    inv_id = [i.attrib["source"].lstrip("#") for i in first_skin.findall("c:joints/c:input", NS) if i.attrib.get("semantic") == "INV_BIND_MATRIX"][0]
    inv_arr = [np.fromstring(s.find("c:float_array", NS).text, sep=" ").reshape(-1, 4, 4) for s in first_skin.findall("c:source", NS) if s.attrib["id"] == inv_id][0]
    bind_dae = {nm: np.linalg.inv(im) for nm, im in zip(skin_jnames, inv_arr)}

    # Collect joints in topological parent-before-child order
    joint_list = []  # (sid, orig_name, parent_sid)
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

    # Prepend synthetic ground-origin "model_root" (index 0, parent -1) so root motion/sway stays cleanly grounded!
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

    # 2. Parse all 7 geometries + their skin controllers (skip ID88 translucent eye coverglass shell -> clean crisp eyes!)
    geom_map = {g.attrib["id"]: g for g in root.findall(".//c:library_geometries/c:geometry", NS)}
    ctrl_map = {c.attrib["id"]: c.find("c:skin", NS) for c in root.findall(".//c:library_controllers/c:controller", NS)}

    # Compute exact vertical bounds from main body ID148 to set scale & Z ground shift
    body_g = geom_map["ID148"]
    body_mesh = body_g.find("c:mesh", NS)
    body_srcs = {s.attrib["id"]: np.fromstring(s.find("c:float_array", NS).text, sep=" ") for s in body_mesh.findall("c:source", NS) if s.find("c:float_array", NS) is not None}
    body_pos_id = [i.attrib["source"].lstrip("#") for i in body_mesh.find("c:vertices", NS).findall("c:input", NS) if i.attrib["semantic"] == "POSITION"][0]
    body_pts_g2_raw = body_srcs[body_pos_id].reshape(-1, 3) @ T_DAE_TO_G2.T
    z_min_raw = float(body_pts_g2_raw[:, 2].min())
    z_max_raw = float(body_pts_g2_raw[:, 2].max())
    kaiju_scale = KAIJU_BASE_HEIGHT / (z_max_raw - z_min_raw)
    z_shift = -z_min_raw * kaiju_scale
    print(f"Heisei Gojira normalization: rawZ=[{z_min_raw:.3f}, {z_max_raw:.3f}] -> scale={kaiju_scale:.5f} (64.0 u tall, feet Z=0)")

    # Build bind pose matrices Bd in Ghoul2 space (nb, 4, 4)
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

    # Parse submeshes: (ctrl_id, surf_prefix, shader)
    # ID148=body, ID103/118/133=dorsal fins (dedicated atomic-blue glow shader!), ID163/178=eyes!
    submesh_specs = [
        ("ID147", "body", "models/players/gojira/gojira"),
        ("ID102", "fins_c", "models/players/gojira/gojira_fins"),
        ("ID117", "fins_r", "models/players/gojira/gojira_fins"),
        ("ID132", "fins_l", "models/players/gojira/gojira_fins"),
        ("ID162", "eye_l", "models/players/gojira/gojira_eye"),
        ("ID177", "eye_r", "models/players/gojira/gojira_eye"),
    ]

    surfaces = []
    total_tris = 0
    MAX_V, MAX_T, MAX_B = 850, 1700, 26

    for ctrl_id, prefix, shader in submesh_specs:
        sk = ctrl_map[ctrl_id]
        gid = sk.attrib["source"].lstrip("#")
        g = geom_map[gid]
        mesh = g.find("c:mesh", NS)
        srcs = {s.attrib["id"]: np.fromstring(s.find("c:float_array", NS).text, sep=" ") for s in mesh.findall("c:source", NS) if s.find("c:float_array", NS) is not None}
        pos_id = [i.attrib["source"].lstrip("#") for i in mesh.find("c:vertices", NS).findall("c:input", NS) if i.attrib["semantic"] == "POSITION"][0]
        pts = (srcs[pos_id].reshape(-1, 3) @ T_DAE_TO_G2.T) * kaiju_scale + np.array([0.0, 0.0, z_shift])

        # Skin weights per vertex index
        jnames_s = sk.find(".//c:Name_array", NS).text.split()
        w_id = [i.attrib["source"].lstrip("#") for i in sk.findall("c:vertex_weights/c:input", NS) if i.attrib.get("semantic") == "WEIGHT"][0]
        w_vals = [np.fromstring(s.find("c:float_array", NS).text, sep=" ") for s in sk.findall("c:source", NS) if s.attrib["id"] == w_id][0]
        vw = sk.find("c:vertex_weights", NS)
        vcounts = np.fromstring(vw.find("c:vcount", NS).text, sep=" ", dtype=np.int32)
        v_idx = np.fromstring(vw.find("c:v", NS).text, sep=" ", dtype=np.int32)

        vert_bw = []
        pos_v = 0
        for vc in vcounts:
            wl = []
            for _ in range(vc):
                ji = v_idx[pos_v]
                wi = v_idx[pos_v + 1]
                pos_v += 2
                w = float(w_vals[wi])
                if w > 1e-5 and 0 <= ji < len(jnames_s):
                    wl.append((w, sid_to_idx[jnames_s[ji]]))
            wl = sorted(wl, key=lambda x: -x[0])[:4]
            if not wl:
                wl = [(1.0, 1)]
            tot = sum(w for w, _ in wl)
            vert_bw.append([(b, w / tot) for w, b in wl])

        # Parse triangles (vertex, normal, texcoord indices)
        nrm_arr = None
        uv_arr = None
        raw_tris = []  # each corner = (vi, ni, uvi)
        for prim in list(mesh.findall("c:triangles", NS)) + list(mesh.findall("c:polylist", NS)):
            inps = prim.findall("c:input", NS)
            stride = max(int(i.attrib.get("offset", 0)) for i in inps) + 1
            v_off = n_off = t_off = None
            for i in inps:
                sem = i.attrib.get("semantic")
                off = int(i.attrib.get("offset", 0))
                sid_ref = i.attrib["source"].lstrip("#")
                if sem == "VERTEX":
                    v_off = off
                elif sem == "NORMAL":
                    n_off = off
                    nrm_arr = srcs[sid_ref].reshape(-1, 3) @ T_DAE_TO_G2.T
                    nl = np.linalg.norm(nrm_arr, axis=1, keepdims=True)
                    nrm_arr = np.divide(nrm_arr, np.where(nl > 1e-8, nl, 1.0))
                elif sem == "TEXCOORD":
                    t_off = off
                    uv_arr = srcs[sid_ref].reshape(-1, 2)
            p_arr = np.fromstring(prim.find("c:p", NS).text, sep=" ", dtype=np.int32)
            vc_el = prim.find("c:vcount", NS)
            if vc_el is not None and vc_el.text:
                vcs = np.fromstring(vc_el.text, sep=" ", dtype=np.int32)
                cur = 0
                for c_len in vcs:
                    corners = []
                    for k in range(c_len):
                        base = cur + k * stride
                        vi = int(p_arr[base + v_off])
                        ni = int(p_arr[base + n_off]) if n_off is not None else -1
                        ti = int(p_arr[base + t_off]) if t_off is not None else -1
                        corners.append((vi, ni, ti))
                    for k in range(1, c_len - 1):
                        raw_tris.append((corners[0], corners[k], corners[k + 1]))
                    cur += c_len * stride
            else:
                n_tri = len(p_arr) // (3 * stride)
                for t in range(n_tri):
                    corners = []
                    for k in range(3):
                        base = (t * 3 + k) * stride
                        vi = int(p_arr[base + v_off])
                        ni = int(p_arr[base + n_off]) if n_off is not None else -1
                        ti = int(p_arr[base + t_off]) if t_off is not None else -1
                        corners.append((vi, ni, ti))
                    raw_tris.append(tuple(corners))

        # Check Collada winding vs outward vertex normals -> JKA GLM expects CW outward winding!
        if nrm_arr is not None and raw_tris:
            dots = []
            for c0, c1, c2 in raw_tris[::max(1, len(raw_tris) // 500)]:
                p0, p1, p2 = pts[c0[0]], pts[c1[0]], pts[c2[0]]
                # CW normal in JKA = cross(p2-p0, p1-p0)
                cw_n = np.cross(p2 - p0, p1 - p0)
                vn = nrm_arr[c0[1]] + nrm_arr[c1[1]] + nrm_arr[c2[1]]
                dots.append(float(np.dot(cw_n, vn)))
            if np.mean(dots) < 0.0:
                raw_tris = [(a, c, b) for (a, b, c) in raw_tris]

        # Sort tris by dominant bone for tight <=26 bone chunking
        raw_tris.sort(key=lambda t: vert_bw[t[0][0]][0][0])

        cur_tris = []
        cur_cmap = {}
        cur_bones = set()
        chunk_idx = 0

        def flush():
            nonlocal cur_tris, cur_cmap, cur_bones, chunk_idx, total_tris
            if not cur_tris:
                return
            brefs = sorted(cur_bones)
            blocal = {b: i for i, b in enumerate(brefs)}
            verts = [None] * len(cur_cmap)
            for key, lidx in cur_cmap.items():
                vi, ni, ti = key
                bw = vert_bw[vi]
                n = tuple(float(x) for x in nrm_arr[ni]) if (nrm_arr is not None and ni >= 0) else (0.0, 0.0, 1.0)
                if uv_arr is not None and ti >= 0:
                    u = float(uv_arr[ti, 0])
                    # Collada UV v is bottom-up (often 1.0..2.0); JKA GLM v is top-down (1.0 - v)
                    v = 1.0 - float(uv_arr[ti, 1])
                else:
                    u, v = 0.0, 0.0
                verts[lidx] = {
                    "co": tuple(float(x) for x in pts[vi]),
                    "n": n,
                    "uv": (u, v),
                    "w": [float(wt) for _, wt in bw],
                    "b": [blocal[b] for b, _ in bw],
                }
            sname = prefix if chunk_idx == 0 else f"{prefix}_{chunk_idx:02d}"
            surfaces.append({
                "name": sname,
                "flags": 0,
                "shader": shader,
                "parent": -1 if len(surfaces) == 0 else 0,
                "verts": verts,
                "tris": cur_tris,
                "brefs": brefs,
            })
            total_tris += len(cur_tris)
            chunk_idx += 1
            cur_tris = []
            cur_cmap = {}
            cur_bones = set()

        for tri in raw_tris:
            if tri[0][0] == tri[1][0] or tri[1][0] == tri[2][0] or tri[0][0] == tri[2][0]:
                continue
            tbones = set()
            new_v = 0
            for c_key in tri:
                if c_key not in cur_cmap:
                    new_v += 1
                    for b, _ in vert_bw[c_key[0]]:
                        tbones.add(b)
            if cur_tris and (
                len(cur_cmap) + new_v > MAX_V
                or len(cur_tris) + 1 > MAX_T
                or len(cur_bones | tbones) > MAX_B
            ):
                flush()
            ltri = []
            for c_key in tri:
                if c_key not in cur_cmap:
                    cur_cmap[c_key] = len(cur_cmap)
                    for b, _ in vert_bw[c_key[0]]:
                        cur_bones.add(b)
                ltri.append(cur_cmap[c_key])
            cur_tris.append(tuple(ltri))
        flush()

    print(f"Heisei Gojira mesh: {total_tris:,} tris across {len(surfaces)} GLM surfaces (max bones/surf={max(len(s['brefs']) for s in surfaces)})")

    # 3. Add Ghoul2 bolt surfaces (*mouth, *chest, *tail_mid, *tail_tip) using exact MDX_TAG_ORIGIN=2 convention
    # In Ghoul2 space, forward = -Y, up = +Z
    surfaces.append(make_bolt_surface(
        "*mouth", sid_to_idx["joint61"],
        Bd[sid_to_idx["joint66"], :3, 3] + np.array([0.0, -3.5, -1.2]),
        fwd_dir=np.array([0.0, 1.0, 0.0]),  # NEGATIVE_Y = -Y (forward out of mouth!)
        up_dir=np.array([0.0, 0.0, 1.0]),
    ))
    surfaces.append(make_bolt_surface(
        "*chest", sid_to_idx["joint28"],
        Bd[sid_to_idx["joint28"], :3, 3] + np.array([0.0, -5.0, 2.0]),
        fwd_dir=np.array([0.0, 1.0, 0.0]),
        up_dir=np.array([0.0, 0.0, 1.0]),
    ))
    surfaces.append(make_bolt_surface(
        "*tail_mid", sid_to_idx["joint19"],
        Bd[sid_to_idx["joint19"], :3, 3],
        fwd_dir=np.array([0.0, 1.0, 0.0]),
        up_dir=np.array([0.0, 0.0, 1.0]),
    ))
    surfaces.append(make_bolt_surface(
        "*tail_tip", sid_to_idx["joint25"],
        Bd[sid_to_idx["joint25"], :3, 3],
        fwd_dir=np.array([0.0, 1.0, 0.0]),
        up_dir=np.array([0.0, 0.0, 1.0]),
    ))

    # 4. Procedural Hierarchical FK Animator for all 66 joints!
    # Relative bind matrices: L_rest[i] = inv(Bd[par[i]]) @ Bd[i]
    L_rest = np.empty_like(Bd)
    for i in range(nb):
        L_rest[i] = Bd[i] if par[i] < 0 else Bd_inv[par[i]] @ Bd[i]

    def eval_pose(rot_deltas: dict, root_shift: np.ndarray = None) -> np.ndarray:
        """rot_deltas: {joint_sid: (pitch_deg, yaw_deg, roll_deg)} applied in world/G2 axes around joint pivot!
        Because every bone in ch01a_00.dae is neatly stacked along G2 axes, applying a local delta rotation
        R_delta = inv(Bd[i][:3,:3]) @ R_g2 @ Bd[i][:3,:3] lets us specify intuitive (pitch, yaw, roll) in G2 space!
        """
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
                    # Conjugate by bone's rest orientation so rotation is strictly in G2 pitch/yaw/roll!
                    Rb = Bd[i, :3, :3]
                    R_loc = Rb.T @ R_g2 @ Rb
                    M_loc[:3, :3] = M_loc[:3, :3] @ R_loc
                G[i] = G[par[i]] @ M_loc
        # Keep feet cleanly grounded (shift Z so lowest foot bone stays at rest Z unless explicitly lifted)
        return G

    tail_chain = [f"joint{k}" for k in range(14, 26)]  # 12 tail joints!

    def make_idle_frame(t: float) -> np.ndarray:
        """Menacing Kaiju heavy breathing + subtle head scan + natural curled S-wave tail!"""
        s1 = math.sin(2.0 * math.pi * t)
        c1 = math.cos(2.0 * math.pi * t)
        s2 = math.sin(4.0 * math.pi * t)
        rd = {
            "joint13": (-2.0 + 1.8 * s1, 2.5 * c1, 0.0),
            "joint26": (-1.5 + 1.5 * s1, 1.5 * c1, 0.0),
            "joint28": (2.0 + 2.2 * s1, 2.0 * c1, 0.0),
            "joint58": (2.0 - 1.5 * s1, 4.0 * c1, 0.0),
            "joint59": (1.5 - 1.0 * s1, 3.0 * c1, 0.0),
            "joint61": (-2.0 + 1.5 * s1, 4.0 * c1, 1.5 * s1),
            "joint65": (-8.0 - 5.0 * (0.5 + 0.5 * s1), 0.0, 0.0),  # slightly parted breathing jaw!
            # Arms held aggressively forward & ready
            "joint30": (8.0 + 3.0 * s1, -6.0, -5.0),
            "joint31": (12.0 + 4.0 * s1, 0.0, 0.0),
            "joint44": (8.0 + 3.0 * s1, +6.0, +5.0),
            "joint45": (12.0 + 4.0 * s1, 0.0, 0.0),
        }
        # Natural graceful S-curve tail (curled ~55 deg right then sweeping back left so it never looks like a rigid stick!)
        for k, js in enumerate(tail_chain):
            phase = 2.0 * math.pi * t - k * 0.42
            base_curl = -7.5 if k < 6 else +6.0
            sway = (2.8 + 0.5 * k) * math.sin(phase)
            lift = 1.2 * math.cos(phase * 0.5) if k >= 3 else 0.0
            rd[js] = (lift, base_curl + sway, 0.0)
        return eval_pose(rd, np.array([0.0, 0.0, 0.45 * s1]))

    def make_tail_block_frame(t: float) -> np.ndarray:
        """Street-blocking Kaiju stance: massive tail curled sharply across the side/front roadway (-95 deg sweep)!"""
        s1 = math.sin(2.0 * math.pi * t)
        c1 = math.cos(2.0 * math.pi * t)
        rd = {
            "joint13": (-5.0 + 2.0 * s1, -8.0 + 3.0 * c1, 0.0),
            "joint26": (-3.0 + 1.5 * s1, -5.0, 0.0),
            "joint28": (3.0 + 2.0 * s1, 8.0 + 3.0 * c1, 0.0),
            "joint58": (4.0, 10.0 + 4.0 * c1, 0.0),
            "joint61": (-4.0 + 2.0 * s1, 10.0 + 5.0 * c1, 0.0),
            "joint65": (-14.0 - 6.0 * (0.5 + 0.5 * s1), 0.0, 0.0),
            "joint30": (14.0 + 4.0 * s1, -10.0, -8.0),
            "joint31": (18.0, 0.0, 0.0),
            "joint44": (14.0 + 4.0 * s1, +10.0, +8.0),
            "joint45": (18.0, 0.0, 0.0),
        }
        # Dramatic curved roadblock tail sweeping smoothly 105 deg across the street!
        for k, js in enumerate(tail_chain):
            phase = 2.0 * math.pi * t - k * 0.35
            base_yaw = -11.5 if k < 8 else -4.5
            sway = (1.8 + 0.4 * k) * math.sin(phase)
            rd[js] = (0.5 if k == 0 else 0.0, base_yaw + sway, 0.0)
        return eval_pose(rd, np.array([0.0, 0.0, 0.5 * s1]))

    def make_roar_frame(t: float) -> np.ndarray:
        """Iconic Heisei Gojira skyward roar: head rears back, jaw opens 42 deg, arms flare wide, tail lashes!"""
        # Envelope: quick wind-up (0..0.22), sustained roaring peak (0.22..0.72), settle (0.72..1.0)
        if t < 0.22:
            env = math.sin((t / 0.22) * math.pi * 0.5)
        elif t < 0.72:
            env = 1.0 + 0.08 * math.sin((t - 0.22) / 0.50 * 8.0 * math.pi)
        else:
            env = math.cos(((t - 0.72) / 0.28) * math.pi * 0.5)
        trem = math.sin(t * 24.0 * math.pi) * max(0.0, env - 0.4)
        rd = {
            "joint13": (6.0 * env, 0.0, 0.0),
            "joint26": (5.0 * env, 0.0, 0.0),
            "joint28": (8.0 * env, 2.5 * trem, 0.0),
            "joint58": (12.0 * env, 3.0 * trem, 0.0),
            "joint59": (14.0 * env, 0.0, 0.0),
            "joint60": (12.0 * env, 0.0, 0.0),
            "joint61": (10.0 * env, 4.0 * trem, 2.0 * trem),
            "joint65": (-42.0 * env - 3.0 * trem, 0.0, 0.0),  # wide open roaring jaw!
            # Flare arms dramatically out and back
            "joint30": (22.0 * env, -22.0 * env, -18.0 * env),
            "joint31": (26.0 * env, -10.0 * env, 0.0),
            "joint44": (22.0 * env, +22.0 * env, +18.0 * env),
            "joint45": (26.0 * env, +10.0 * env, 0.0),
        }
        for k, js in enumerate(tail_chain):
            whip = math.sin(t * 4.0 * math.pi - k * 0.45) * (5.5 + 0.7 * k) * env
            rd[js] = (1.8 * env if k < 4 else 0.0, -5.0 + whip, 0.0)
        return eval_pose(rd, np.array([0.0, 0.0, 1.2 * env]))

    def make_tail_whip_frame(t: float) -> np.ndarray:
        """Massive horizontal Kaiju tail whip sweep!"""
        s = math.sin(2.0 * math.pi * t)
        rd = {
            "joint13": (-4.0, 18.0 * s, 0.0),
            "joint28": (4.0, -14.0 * s, 0.0),
            "joint61": (0.0, -10.0 * s, 0.0),
            "joint65": (-18.0 * abs(s), 0.0, 0.0),
        }
        for k, js in enumerate(tail_chain):
            lag = math.sin(2.0 * math.pi * t - k * 0.28)
            rd[js] = (1.5 * abs(lag) if k > 2 else 0.0, 14.0 * lag, 0.0)
        return eval_pose(rd)

    def make_stagger_frame(t: float) -> np.ndarray:
        """Heavy hit recoil when cleaved by EVA's giant lightsaber!"""
        env = math.sin(t * math.pi)
        rd = {
            "joint13": (10.0 * env, -12.0 * env, 5.0 * env),
            "joint28": (12.0 * env, -10.0 * env, 6.0 * env),
            "joint58": (14.0 * env, -8.0 * env, 0.0),
            "joint61": (16.0 * env, -10.0 * env, 8.0 * env),
            "joint65": (-34.0 * env, 0.0, 0.0),
            "joint30": (25.0 * env, -20.0 * env, -22.0 * env),
            "joint44": (25.0 * env, +20.0 * env, +22.0 * env),
        }
        for k, js in enumerate(tail_chain):
            rd[js] = (2.0 * env if k < 5 else 0.0, -6.0 + 8.0 * math.sin(t * 2.0 * math.pi - k * 0.35), 0.0)
        return eval_pose(rd, np.array([0.0, 2.5 * env, 0.0]))

    def make_impaled_frame(t: float) -> np.ndarray:
        """Limp twitching impaled pose — pinned to Star Destroyer hull with head/arms/tail hanging downward!"""
        s = math.sin(2.0 * math.pi * t)
        rd = {
            "joint13": (-8.0, 0.0, 2.0 * s),
            "joint28": (-10.0, 0.0, 2.0 * s),
            "joint58": (-14.0, 3.0 * s, 0.0),
            "joint59": (-12.0, 2.0 * s, 0.0),
            "joint61": (-16.0 + 2.5 * s, 4.0 * s, 5.0),
            "joint65": (-26.0 - 4.0 * s, 0.0, 0.0),
            # Limp dangling arms & legs
            "joint30": (-32.0 + 2.0 * s, 8.0, 12.0),
            "joint31": (-12.0, 0.0, 0.0),
            "joint44": (-32.0 - 2.0 * s, -8.0, -12.0),
            "joint45": (-12.0, 0.0, 0.0),
            "joint2": (-12.0, 0.0, 4.0),
            "joint4": (-18.0, 0.0, 0.0),
            "joint7": (-10.0, 0.0, -4.0),
            "joint9": (-16.0, 0.0, 0.0),
        }
        for k, js in enumerate(tail_chain):
            rd[js] = (-7.5 if k < 6 else -3.0, 2.5 * math.sin(2.0 * math.pi * t - k * 0.4), 0.0)
        return eval_pose(rd)

    def make_dead_frame(t: float) -> np.ndarray:
        """Collapsing fall to the ground."""
        e = min(1.0, t * 1.25)
        e = e * e * (3.0 - 2.0 * e)
        rd = {
            "joint1": (-65.0 * e, 0.0, 15.0 * e),
            "joint58": (-15.0 * e, 0.0, 0.0),
            "joint65": (-28.0 * e, 0.0, 0.0),
            "joint30": (-25.0 * e, -15.0 * e, 0.0),
            "joint44": (-25.0 * e, +15.0 * e, 0.0),
        }
        for k, js in enumerate(tail_chain):
            rd[js] = (3.5 * e if k < 5 else 0.0, -6.0 * e, 0.0)
        return eval_pose(rd, np.array([0.0, 0.0, -14.0 * e]))


    # --- walk and breath (appended after DEAD so the earlier frame ranges stay put; bg_kaiju.h kaijuClipTable) ---
    # The leg pitch that swings a foot forward (-Y) depends on how the rig's bones are oriented: measure it here.
    def _fwd_sign(hip: str, ankle: str) -> float:
        G = eval_pose({hip: (20.0, 0.0, 0.0)})
        return 1.0 if G[sid_to_idx[ankle], 1, 3] < Bd[sid_to_idx[ankle], 1, 3] else -1.0

    LEGS = [("joint7", "joint9", "joint10", 0.25), ("joint2", "joint4", "joint5", 0.75)]  # (hip, knee, ankle, plant phase): +X (left) leg plants at 1/4, -X (right) at 3/4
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
        rd = {
            "joint13": (-2.0, 5.0 * s1, 0.0),
            "joint26": (-1.0, -2.5 * s1, 0.0),
            "joint28": (1.5 + 1.0 * c2, -2.0 * s1, 0.0),
            "joint58": (1.5, 2.0 * s1, 0.0),
            "joint61": (-3.0 + 1.5 * c2, 3.0 * s1, 0.0),
            "joint65": (-6.0, 0.0, 0.0),
            "joint30": (8.0 - 6.0 * s1, -6.0, -5.0),
            "joint31": (12.0, 0.0, 0.0),
            "joint44": (8.0 + 6.0 * s1, +6.0, +5.0),
            "joint45": (12.0, 0.0, 0.0),
        }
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
        rd = {
            "joint13": (6.0 * env - 7.0 * fire, 0.0, 0.0),
            "joint26": (4.0 * env - 5.0 * fire, 0.0, 0.0),
            "joint28": (6.0 * env - 4.0 * fire, 1.5 * trem, 0.0),
            "joint58": (10.0 * env - 12.0 * fire, 2.0 * trem, 0.0),
            "joint59": (12.0 * env - 14.0 * fire, 0.0, 0.0),
            "joint60": (8.0 * env - 8.0 * fire, 0.0, 0.0),
            "joint61": (6.0 * env - 4.0 * fire, 2.5 * trem, 0.0),
            "joint65": (-10.0 * env - 32.0 * fire - 3.0 * trem, 0.0, 0.0),
            "joint30": (18.0 * env + 6.0 * fire, -16.0 * env, -12.0 * env),
            "joint31": (20.0 * env, -8.0 * env, 0.0),
            "joint44": (18.0 * env + 6.0 * fire, +16.0 * env, +12.0 * env),
            "joint45": (20.0 * env, +8.0 * env, 0.0),
        }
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

    all_G = [Bd.copy()]  # frame 0 = rest pose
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

    # GLA pool: F = G @ inv(Bd), A_root = F_root, A_child = inv(F_parent) @ F_child
    F = G_all @ Bd_inv[None, :, :, :]
    Fi = np.linalg.inv(F)
    A = np.empty_like(F)
    for i in range(nb):
        A[:, i] = F[:, i] if par[i] < 0 else Fi[:, par[i]] @ F[:, i]

    flat_pool = jkagla.encode(A[:, :, :3, :].reshape(-1, 3, 4))
    uniq_pool, inv_idx = np.unique(flat_pool, axis=0, return_inverse=True)
    idx_mat = inv_idx.reshape(n_total, nb).astype(np.int64)

    mdir = stage / "models" / "players" / "gojira"
    mdir.mkdir(parents=True, exist_ok=True)
    gla_rel = "models/players/gojira/model"
    gla_bytes = jkagla.write(str(mdir / "model.gla"), gla_rel, 1.0, gla_bones, idx_mat, uniq_pool)
    glm_bytes = jka.write_glm(str(mdir / "model.glm"), "models/players/gojira/model.glm", gla_rel, nb, surfaces)
    print(f"Gojira GLM ({glm_bytes // 1024} KB) + GLA ({gla_bytes // 1024} KB, {n_total} frames, {len(uniq_pool)} pool mats) written!")

    # Write model_default.skin
    skin_lines = []
    for s in surfaces:
        if s["flags"] == 0:
            skin_lines.append(f"{s['name']},{s['shader']}")
    (mdir / "model_default.skin").write_text("\n".join(skin_lines) + "\n", encoding="utf-8")

    # Write animation.cfg
    cfg_lines = ["// Heisei Godzilla animation.cfg (auto-generated by tools/kaiju/build_kaiju_pack.py)"]
    for k, (sf, nf, lp, fps) in anim_table.items():
        cfg_lines.append(f"//   {k:22s} start={sf:3d} count={nf:2d} loop={lp:2d} fps={fps}")
    cfg_lines.append(f"BOTH_STAND1\t{anim_table['KAIJU_ANIM_IDLE'][0]}\t{anim_table['KAIJU_ANIM_IDLE'][1]}\t0\t24")
    (mdir / "animation.cfg").write_text("\n".join(cfg_lines) + "\n", encoding="utf-8")


def write_shaders(stage: Path):
    sdir = stage / "shaders"
    sdir.mkdir(parents=True, exist_ok=True)
    shader_txt = """// Heisei Godzilla shaders (PBR normal relief + pulsing atomic-blue dorsal fins)

models/players/gojira/gojira
{
	q3map_nolightmap
	{
		map models/players/gojira/gojira.png
		normalMap models/players/gojira/gojira_n.png
		rgbGen lightingDiffuse
	}
}

models/players/gojira/gojira_fins
{
	q3map_nolightmap
	{
		map models/players/gojira/gojira.png
		normalMap models/players/gojira/gojira_n.png
		rgbGen lightingDiffuse
	}
	{
		map models/players/gojira/gojira_fins_glow.png
		blendFunc GL_ONE GL_ONE
		rgbGen wave sin 0.28 0.14 0 0.45
	}
}

models/players/gojira/gojira_fins_atomic
{
	q3map_nolightmap
	{
		map models/players/gojira/gojira.png
		normalMap models/players/gojira/gojira_n.png
		rgbGen lightingDiffuse
	}
	{
		map models/players/gojira/gojira_fins_glow.png
		blendFunc GL_ONE GL_ONE
		rgbGen wave sin 0.95 0.25 0 2.4
	}
}

models/players/gojira/gojira_eye
{
	q3map_nolightmap
	{
		map models/players/gojira/gojira_eye.png
		rgbGen lightingDiffuse
	}
	{
		map models/players/gojira/gojira_eye.png
		blendFunc GL_ONE GL_ONE
		rgbGen const ( 0.22 0.16 0.06 )
	}
}
"""
    (sdir / "gojira.shader").write_text(shader_txt, encoding="utf-8")
    (sdir / "gojira.mtr").write_text(shader_txt, encoding="utf-8")
    print("Shaders written: shaders/gojira.shader + shaders/gojira.mtr")


def pack_pk3(stage: Path, pk3_out: Path):
    pk3_out.parent.mkdir(parents=True, exist_ok=True)
    files = sorted(p for p in stage.rglob("*") if p.is_file())
    with zipfile.ZipFile(pk3_out, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
        for f in files:
            zf.write(f, f.relative_to(stage).as_posix())
    print(f"Packed {len(files)} files -> {pk3_out} ({pk3_out.stat().st_size // 1024} KB)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", default=str(REPO_ROOT.parent / "kaiju-pack" / "stage"))
    ap.add_argument("--pk3", default=str(REPO_ROOT.parent / "kaiju-pack" / "zz_kaiju_heisei.pk3"))
    args = ap.parse_args()

    stage = Path(args.stage)
    stage.mkdir(parents=True, exist_ok=True)
    build_textures(stage)
    build_gojira_glm_gla(stage)
    write_shaders(stage)
    pack_pk3(stage, Path(args.pk3))


if __name__ == "__main__":
    main()
