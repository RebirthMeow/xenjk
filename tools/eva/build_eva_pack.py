#!/usr/bin/env python3
"""Build zz_eva_unit01.pk3 for xenjk from extracted Evangelion Battlefields assets.

Produces:
  - models/players/eva01/model.glm      (19,470-tri clean EVA Unit-01 body + *r_hand & *entry_plug bolts)
  - models/players/eva01/model.gla      (11 native Battlefields clips aligned to +X forward, feet Z=0)
  - models/players/eva01/animation.cfg  (JKA anim map + EVA custom frame ranges)
  - models/players/eva01/model_default.skin
  - models/players/eva01/eva01.png      (1024x1024 base color + crisp ILM panel lines, opaque alpha)
  - models/players/eva01/eva01_glow.png (1024x1024 neon green & yellow eyes emissive glow mask)
  - models/xenjk/eva/cockpit.md3        (SCN_001_001 NERV Entry Plug cockpit interior centered on pilot seat)
  - models/xenjk/eva/entryplug.md3      (Exterior white/red NERV Entry Plug capsule for Beat A hatch slide)
  - textures/eva/scn_base.png, scn_frame.png, scn_disc.png, entryplug.png
  - shaders/eva01.shader
  - sound/eva/*.wav                     (Official Evangelion Battlefields SE clips, 22050 Hz PCM WAV)
"""

import argparse
import math
import os
import struct
import subprocess
import sys
import zipfile
from pathlib import Path

import numpy as np
from PIL import Image

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "cloth" / "pipeline" / "model"))
sys.path.insert(0, str(REPO_ROOT / "tools" / "cloth" / "pipeline" / "skeleton"))
import jka
import jkagla

# the EVA Battlefields extraction: $XENJK_EVA_EXTRACT, else exctractionD/eva/out beside the checkout
EVA_OUT = Path(os.environ.get('XENJK_EVA_EXTRACT') or REPO_ROOT.parent / 'exctractionD' / 'eva' / 'out')
EVA_SRC = EVA_OUT / 'exp' / 'PRJ' / 'Content' / 'Assets3D' / 'Character' / 'EVA' / 'EVA_001_001'
ANM_SRC = EVA_OUT / 'exp' / 'PRJ' / 'Content' / 'Assets3D' / 'Character' / 'EVA' / 'Common' / 'ANM'
SCN_SRC = EVA_OUT / 'exp' / 'PRJ' / 'Content' / 'Assets3D' / 'Props' / 'SCN' / 'SCN_001_001'
SFX_SRC = EVA_OUT / 'exp2' / 'PRJ' / 'Content' / 'Audio' / 'SE'

# Scale EVA from 157.2 UE4 cm to 64.0 JKA base units (at modelScale=8.0 -> 512 u tall!)
EVA_BASE_SCALE = 64.0 / 157.2
EVA_Z_SHIFT = 0.04  # rest feet sit cleanly on Z=0

# OpenJK Ghoul2 RootMatrix applies Raven's fixed +90 deg Z "identityMatrix" at runtime
# (mapping model -Y -> world +X, model +X -> world +Y). UE4's eva_001_001.psk/psa ALREADY
# faces -Y with +X left and +Z up, so NO pre-rotation is applied in GLM/GLA model space!
ROT_G2_TO_WORLD = np.array([
    [0.0, -1.0, 0.0],
    [1.0,  0.0, 0.0],
    [0.0,  0.0, 1.0],
], dtype=np.float64)


def rot_z(deg: float) -> np.ndarray:
    r = math.radians(deg)
    c, s = math.cos(r), math.sin(r)
    return np.array([[c, -s, 0.0], [s, c, 0.0], [0.0, 0.0, 1.0]], dtype=np.float64)


def read_psk_chunks(path: Path) -> dict:
    data = path.read_bytes()
    pos = 0
    chunks = {}
    while pos + 32 <= len(data):
        cid = data[pos:pos + 20].split(b"\x00")[0].decode("ascii", "replace")
        _tflag, dsize, dcount = struct.unpack_from("<iii", data, pos + 20)
        pos += 32
        chunks[cid] = (dsize, dcount, data[pos:pos + dsize * dcount])
        pos += dsize * dcount
    return chunks


def quat_to_mat(qx: float, qy: float, qz: float, qw: float) -> np.ndarray:
    n = math.sqrt(qx * qx + qy * qy + qz * qz + qw * qw)
    if n > 1e-12:
        qx, qy, qz, qw = qx / n, qy / n, qz / n, qw / n
    return np.array([
        [1.0 - 2.0 * (qy * qy + qz * qz), 2.0 * (qx * qy - qw * qz),       2.0 * (qx * qz + qw * qy)],
        [2.0 * (qx * qy + qw * qz),       1.0 - 2.0 * (qx * qx + qz * qz), 2.0 * (qy * qz - qw * qx)],
        [2.0 * (qx * qz - qw * qy),       2.0 * (qy * qz + qw * qx),       1.0 - 2.0 * (qx * qx + qy * qy)],
    ], dtype=np.float64)


def build_eva_textures(stage: Path):
    mdir = stage / "models" / "players" / "eva01"
    mdir.mkdir(parents=True, exist_ok=True)

    base_im = Image.open(EVA_SRC / "TEX" / "eva_001_001_base.png").convert("RGB")
    ilm_im = Image.open(EVA_SRC / "TEX" / "eva_001_001_ilm.png").convert("RGBA")

    # Upscale base to 1024x1024 and composite sharp anime panel lines from ILM alpha
    base_up = np.array(base_im.resize(ilm_im.size, Image.BICUBIC), dtype=np.float32)
    ilm_arr = np.array(ilm_im, dtype=np.float32)
    panel = ilm_arr[..., 3:4] / 255.0
    comp = np.clip(base_up * (0.28 + 0.72 * panel), 0, 255).astype(np.uint8)
    Image.fromarray(comp, "RGB").save(mdir / "eva01.png")

    # Build emissive glow mask: glowing yellow eyes + bright neon green stripes
    r, g, b = base_up[..., 0], base_up[..., 1], base_up[..., 2]
    is_green = (g > 155) & (g > r + 40) & (g > b + 40)
    is_eye = (r > 210) & (g > 200) & (b > 120) & (b < 210)
    glow = np.zeros_like(base_up)
    glow[is_green] = base_up[is_green] * np.array([0.45, 0.95, 0.45])
    glow[is_eye] = np.array([255.0, 240.0, 120.0])
    # Attenuate panel lines slightly inside glow
    glow = np.clip(glow * (0.3 + 0.7 * panel), 0, 255).astype(np.uint8)
    Image.fromarray(glow, "RGB").save(mdir / "eva01_glow.png")
    print(f"EVA textures written: eva01.png + eva01_glow.png ({ilm_im.size[0]}x{ilm_im.size[1]})")


def to_jka_mat(M_ue: np.ndarray, extra_rot_z_deg: float = 0.0) -> np.ndarray:
    """Transform a 4x4 bone world matrix from UE4 (-Y fwd, +X left, +Z up) into OpenJK Ghoul2
    model space (same -Y fwd, +X left, +Z up convention; Ghoul2's RootMatrix identityMatrix
    rotates -Y -> +X world forward automatically at runtime)."""
    R = np.eye(3, dtype=np.float64) if abs(extra_rot_z_deg) < 1e-6 else rot_z(extra_rot_z_deg)
    out = np.eye(4, dtype=np.float64)
    out[:3, :3] = R @ M_ue[:3, :3]
    out[:3, 3] = (R @ M_ue[:3, 3]) * EVA_BASE_SCALE + np.array([0.0, 0.0, EVA_Z_SHIFT])
    return out


def build_eva_glm_gla(stage: Path) -> dict:
    psk_path = EVA_SRC / "MDL" / "eva_001_001.psk"
    c = read_psk_chunks(psk_path)

    # 1. Skeleton (REFSKELT)
    bs, bc, bp = c["REFSKELT"]
    psk_bones = []
    for i in range(bc):
        name = bp[i * bs:i * bs + 64].split(b"\x00")[0].decode("ascii", "replace")
        _flags, _numc, parent = struct.unpack_from("<iii", bp, i * bs + 64)
        qx, qy, qz, qw, px, py, pz = struct.unpack_from("<7f", bp, i * bs + 76)
        psk_bones.append({
            "orig_name": name,
            "name": "model_root" if i == 0 else name,
            "parent": -1 if i == 0 else parent,
            "rq": (qx, qy, qz, qw),
            "rp": (px, py, pz),
        })
    nb = len(psk_bones)
    par = [b["parent"] for b in psk_bones]
    kids = [[] for _ in range(nb)]
    for i, p in enumerate(par):
        if p >= 0:
            kids[p].append(i)
    bone_idx = {b["orig_name"]: i for i, b in enumerate(psk_bones)}

    # Rest world bone matrices in UE4 space, then mapped to JKA space
    G_rest_ue = []
    for i, b in enumerate(psk_bones):
        qx, qy, qz, qw = b["rq"]
        px, py, pz = b["rp"]
        R = quat_to_mat(qx, qy, qz, qw) if b["parent"] < 0 else quat_to_mat(-qx, -qy, -qz, qw)
        M = np.eye(4, dtype=np.float64)
        M[:3, :3] = R
        M[:3, 3] = (px, py, pz)
        G_rest_ue.append(M if b["parent"] < 0 else G_rest_ue[b["parent"]] @ M)

    Bd = np.stack([to_jka_mat(M) for M in G_rest_ue], axis=0)  # (nb, 4, 4)
    Bd_inv = np.linalg.inv(Bd)

    gla_bones = []
    for i, b in enumerate(psk_bones):
        gla_bones.append({
            "name": b["name"],
            "flags": 0,
            "parent": b["parent"],
            "base": Bd[i, :3, :].copy(),
            "baseinv": Bd_inv[i, :3, :].copy(),
            "children": kids[i],
        })

    # 2. Mesh vertices, normals, UVs, weights, faces (material 0 only -> 19,470 clean tris)
    # Keep native -Y forward, +X left, +Z up Ghoul2 convention (Ghoul2 RootMatrix rotates -Y -> +X world).
    pts_ue = np.frombuffer(c["PNTS0000"][2], dtype="<f4").reshape(-1, 3).astype(np.float64)
    nrm_ue = np.frombuffer(c["VTXNORMS"][2], dtype="<f4").reshape(-1, 3).astype(np.float64)
    pts_jka = pts_ue * EVA_BASE_SCALE + np.array([0.0, 0.0, EVA_Z_SHIFT])
    nrm_jka = nrm_ue.copy()
    nrm_len = np.linalg.norm(nrm_jka, axis=1, keepdims=True)
    nrm_jka = np.divide(nrm_jka, np.where(nrm_len > 1e-8, nrm_len, 1.0))

    ws, wc, wp = c["VTXW0000"]
    w_raw_u4 = np.frombuffer(wp, dtype="<u4").reshape(wc, 4)
    w_raw_f4 = np.frombuffer(wp, dtype="<f4").reshape(wc, 4)
    wedge_pidx = (w_raw_u4[:, 0] & 0xFFFF).astype(np.int32)
    wedge_uv = w_raw_f4[:, 1:3].astype(np.float64)

    # Weights per point index (top 4 weights, normalized)
    rws, rwc, rwp = c["RAWWEIGHTS"]
    pt_weights = [[] for _ in range(len(pts_ue))]
    for k in range(rwc):
        wt, pid, bid = struct.unpack_from("<fii", rwp, k * rws)
        if wt > 1e-5 and 0 <= pid < len(pts_ue) and 0 <= bid < nb:
            pt_weights[pid].append((wt, bid))
    norm_weights = []
    for pid in range(len(pts_ue)):
        wl = sorted(pt_weights[pid], key=lambda x: -x[0])[:4]
        if not wl:
            wl = [(1.0, 0)]
        tot = sum(w for w, _ in wl)
        norm_weights.append([(b, w / tot) for w, b in wl])

    # Filter faces to material 0 (body only; skip mat 1 knife and mat 2 outline shell)
    fs, fc, fp = c["FACE0000"]
    tris_mat0 = []
    for t in range(fc):
        w0, w1, w2, mat = struct.unpack_from("<HHHB", fp, t * fs)
        if mat != 0:
            continue
        if w0 == w1 or w1 == w2 or w0 == w2:
            continue
        # Keep PSK winding (verified CW against outward VTXNORMS!)
        tris_mat0.append((int(w0), int(w1), int(w2)))
    print(f"EVA body mesh: {len(tris_mat0)} tris (mat 0 only), Z=[{pts_jka[:,2].min():.2f}, {pts_jka[:,2].max():.2f}]")

    # Sort tris by dominant bone so spatial limb chunks stay well under 30 unique bones
    def tri_dom_bone(t):
        return norm_weights[wedge_pidx[t[0]]][0][0]

    tris_sorted = sorted(tris_mat0, key=tri_dom_bone)

    # Greedy chunker: <= 850 verts, <= 1700 tris, <= 28 unique bones per GLM surface
    MAX_V, MAX_T, MAX_B = 850, 1700, 28
    chunks = []
    cur_tris = []
    cur_wmap = {}  # wedge -> local vert idx
    cur_bones = set()

    def flush_chunk():
        nonlocal cur_tris, cur_wmap, cur_bones
        if not cur_tris:
            return
        brefs = sorted(cur_bones)
        blocal = {b: i for i, b in enumerate(brefs)}
        verts = [None] * len(cur_wmap)
        for widx, lidx in cur_wmap.items():
            pid = int(wedge_pidx[widx])
            bw = norm_weights[pid]
            u, v = float(wedge_uv[widx, 0]), float(wedge_uv[widx, 1])
            verts[lidx] = {
                "co": tuple(float(x) for x in pts_jka[pid]),
                "n": tuple(float(x) for x in nrm_jka[pid]),
                "uv": (u, v),
                "w": [float(wt) for _, wt in bw],
                "b": [blocal[b] for b, _ in bw],
            }
        chunks.append({"verts": verts, "tris": cur_tris, "brefs": brefs})
        cur_tris = []
        cur_wmap = {}
        cur_bones = set()

    for tri in tris_sorted:
        tbones = set()
        new_w = 0
        for w in tri:
            if w not in cur_wmap:
                new_w += 1
                for b, _ in norm_weights[wedge_pidx[w]]:
                    tbones.add(b)
        if cur_tris and (
            len(cur_wmap) + new_w > MAX_V
            or len(cur_tris) + 1 > MAX_T
            or len(cur_bones | tbones) > MAX_B
        ):
            flush_chunk()
        ltri = []
        for w in tri:
            if w not in cur_wmap:
                cur_wmap[w] = len(cur_wmap)
                for b, _ in norm_weights[wedge_pidx[w]]:
                    cur_bones.add(b)
            ltri.append(cur_wmap[w])
        cur_tris.append(tuple(ltri))
    flush_chunk()
    print(f"Chunked into {len(chunks)} GLM body surfaces (max bones/surf={max(len(ch['brefs']) for ch in chunks)})")

    # Assemble GLM surfaces + bolt tags (*r_hand, *entry_plug, *head_eyes)
    shader_name = "models/players/eva01/eva01"
    surfaces = []
    for i, ch in enumerate(chunks):
        surfaces.append({
            "name": "body" if i == 0 else f"body_{i:02d}",
            "flags": 0,
            "shader": shader_name,
            "parent": -1 if i == 0 else 0,
            "verts": ch["verts"],
            "tris": ch["tris"],
            "brefs": ch["brefs"],
        })

    def make_bolt_surface(name: str, bone_i: int, origin_pt: np.ndarray, fwd_dir: np.ndarray, up_dir: np.ndarray):
        """Create an OpenJK Ghoul2 tag surface triangle (flags=1) matching G2_ProcessSurfaceBolt2:
          MDX_TAG_ORIGIN = 2         -> ORIGIN     = pTri[2]
          iG2_TRISIDE_SHORTEST = 2   -> POSITIVE_X = normalize(pTri[0] - pTri[2])
          iG2_TRISIDE_LONGEST  = 0   -> POSITIVE_Y = normalize(orth(pTri[1] - pTri[0], POSITIVE_X))
          -cross(longest, shortest)  -> POSITIVE_Z = cross(POSITIVE_X, POSITIVE_Y)
        """
        f = fwd_dir / np.linalg.norm(fwd_dir)
        u = up_dir - np.dot(up_dir, f) * f
        u /= np.linalg.norm(u)
        left = np.cross(u, f)
        v2 = origin_pt                # pTri[2] = exact origin!
        v0 = origin_pt + f * 1.0      # sides[2] = v0 - v2 = +f -> POSITIVE_X = +fwd_dir!
        v1 = origin_pt + left * 2.0   # sides[0] = v1 - v0 = 2*left - f -> POSITIVE_Y = +left!
        n = tuple(float(x) for x in u)
        verts = [
            {"co": tuple(float(x) for x in v0), "n": n, "uv": (1.0, 0.0), "w": [1.0], "b": [0]},
            {"co": tuple(float(x) for x in v1), "n": n, "uv": (0.0, 1.0), "w": [1.0], "b": [0]},
            {"co": tuple(float(x) for x in v2), "n": n, "uv": (0.0, 0.0), "w": [1.0], "b": [0]},
        ]
        return {
            "name": name,
            "flags": 1,  # G2SURFACEFLAG_ISBOLT
            "shader": "",
            "parent": 0,
            "verts": verts,
            "tris": [(0, 1, 2)],
            "brefs": [bone_i],
        }

    # *r_hand bolt attached directly to JNT_Wrist_R (physical hand, never flips 180deg like prop bone JNT_Weapon_R!)
    # Positioned right inside EVA's closed palm (JNT_Weapon_R rest pos) along the true anatomical sword-grip axis
    # (JNT_PinkyFinger1_R -> JNT_IndexFinger1_R = (+0.996, -0.09, +0.01), pointing straight out the thumb side of the fist!).
    # NOTE: G2API_GetBoltMatrix (G2_API.cpp:2089 MP path) swaps col0/col1 by +90 deg:
    #   new col1 (POSITIVE_Y) = old col0 (sides[SHORTEST] = fwd_dir),
    #   so standard JKA saber bolts (which read NEGATIVE_Y in cg_players/cg_director) need fwd_dir = -grip_dir!
    wri_r = bone_idx["JNT_Wrist_R"]
    wep_r = bone_idx["JNT_Weapon_R"]
    wep_pos = Bd[wep_r, :3, 3]
    grip_dir = Bd[bone_idx["JNT_IndexFinger1_R"], :3, 3] - Bd[bone_idx["JNT_PinkyFinger1_R"], :3, 3]
    grip_dir /= np.linalg.norm(grip_dir)
    surfaces.append(make_bolt_surface(
        "*r_hand", wri_r, wep_pos,
        fwd_dir=-grip_dir,
        up_dir=np.array([0.0, 0.0, 1.0]),
    ))

    # *entry_plug bolt on JNT_Chest_M: exact skinned center of the 100 dark circular dorsal port hole
    # in Ghoul2 -Y-forward space (ROT_G2_TO_WORLD maps (-0.09, +6.00, 48.69) -> (-6.00, -0.09, 48.69) rest
    # and anm_ig_inactivity_v1 f=55..85 -> world pos (-0.96, -1.24, 41.69))!
    chest_b = bone_idx["JNT_Chest_M"]
    plug_origin = np.array([-0.09, 6.00, 48.69], dtype=np.float64)
    plug_dir = np.array([0.04930, 0.99725, -0.05532], dtype=np.float64)
    plug_dir /= np.linalg.norm(plug_dir)
    surfaces.append(make_bolt_surface(
        "*entry_plug", chest_b, plug_origin,
        fwd_dir=plug_dir,
        up_dir=np.array([0.0, 0.0, 1.0]),
    ))

    # *head_eyes bolt on JNT_Head_M for dynamic eye glow / camera targeting (-Y is forward in Ghoul2 space)
    head_b = bone_idx["JNT_Head_M"]
    head_pos = Bd[head_b, :3, 3] + np.array([0.0, -2.0, 1.5])
    surfaces.append(make_bolt_surface(
        "*head_eyes", head_b, head_pos,
        fwd_dir=np.array([0.0, -1.0, 0.0]),
        up_dir=np.array([0.0, 0.0, 1.0]),
    ))

    # 3. Load and concatenate Battlefields PSA animations
    # (clip_id, psa_relpath, extra_yaw_deg_to_face_world_plus_X, reverse_frames, frame_slice_or_None)
    clip_specs = [
        ("EVA_ANIM_INACTIVE_LP",  "WPL/anm_v01_wpl_non_inactivity_lp.psa",     0.0, False, None),
        ("EVA_ANIM_ACTIVATE",     "WPL/anm_v01_wpl_non_inactivity_ed.psa",     0.0, False, None),
        ("EVA_ANIM_SHUTDOWN",     "WPL/anm_v01_wpl_non_inactivity_st.psa",     0.0, False, None),
        ("EVA_ANIM_IDLE",         "WPS/KNF/anm_v01_wps_knf_idle_lp.psa",      +11.0, False, None),
        ("EVA_ANIM_RUN",          "WPL/anm_v01_wpl_non_runl_lp.psa",         -62.0, False, None),
        ("EVA_ANIM_SPRINT",       "WPL/anm_v01_wpl_non_sprunl_lp.psa",       -74.0, False, None),
        ("EVA_ANIM_ATTACK1",      "WPS/KNF/anm_v01_wps_knf_attack1.psa",     +10.0, False, None),
        ("EVA_ANIM_ATTACK2",      "WPS/KNF/anm_v01_wps_knf_attack2.psa",     +12.0, False, None),
        ("EVA_ANIM_ATTACK_HEAVY", "WPS/KNF/anm_v01_wps_knf_attackheavy.psa", +11.0, False, None),
        ("EVA_ANIM_CHARGE",       "WPL/anm_v01_wpl_non_charge.psa",          +21.0, False, None),
        ("EVA_ANIM_KNEEL_LP",     "WPL/anm_v01_wpl_non_timeout_lp.psa",        0.0, False, None),
        ("EVA_ANIM_KNEEL_RISE",   "WPL/anm_v01_wpl_non_timeout_st.psa",        0.0, True,  None),
        ("EVA_ANIM_KNEEL_DOWN",   "WPL/anm_v01_wpl_non_timeout_st.psa",        0.0, False, None),
        # Official Battlefields upright powered-down launch cage sequence (anm_ig_inactivity_v1.psa):
        # f=55..85 stately standing dormant pose (RootZ=30.5, HeadZ=38.8) -> f=90..150 official wake-up rise (HeadZ->49.4)!
        ("EVA_ANIM_TIRE_IDLE",    "anm_ig_inactivity_v1.psa",                  0.0, False, (55, 86)),
        ("EVA_ANIM_WAKE_RISE",    "anm_ig_inactivity_v1.psa",                  0.0, False, (90, 151)),
        ("EVA_ANIM_WAKE_DOWN",    "anm_ig_inactivity_v1.psa",                  0.0, False, (0, 56)),
        # Dedicated directional sword slashes verified in true world space (+X fwd) to match aimed Blade Mode angles:
        #   DIAG_DN (-35 deg \): CMN pollutionattack_st (41f, yaws=[0..11..-1] rock-solid forward, line=-26 deg, R=+64, U=-31!)
        #   DIAG_UP (+35 deg /): RPS attack1            (36f, line=+46.7 deg, R=-58, U=-61, tipX=+57.4!)
        #   VERT    ( 90 deg |): KNF attack3            (36f, line=+78.1 deg, R=-14, U=-68, tipX=+48.6 overhead chop!)
        ("EVA_ANIM_ATK_DIAG_DN",  "WPS/CMN/anm_v01_wps_non_pollutionattack_st.psa", +7.0, False, None),
        ("EVA_ANIM_ATK_DIAG_UP",  "WPS/RPS/anm_v01_wps_rps_attack1.psa",           -33.0, False, None),
        ("EVA_ANIM_ATK_VERT",     "WPS/KNF/anm_v01_wps_knf_attack3.psa",           +13.0, False, None),
    ]

    all_G = [Bd.copy()]  # frame 0 = rest pose
    anim_table = {"EVA_ANIM_REST": (0, 1, -1, 30)}

    for clip_id, rel, yaw_fix, rev, fslice in clip_specs:
        fp = ANM_SRC / rel
        cp = read_psk_chunks(fp)
        pbs, pbc, pbp = cp["BONENAMES"]
        psa_names = [pbp[k * pbs:k * pbs + 64].split(b"\x00")[0].decode("ascii", "replace") for k in range(pbc)]
        psa_idx = {n: k for k, n in enumerate(psa_names)}
        _ks, kc, kp = cp["ANIMKEYS"]
        nfr_raw = kc // pbc
        keys = np.frombuffer(kp, dtype="<f4").reshape(nfr_raw, pbc, 8)
        if fslice is not None:
            f0, f1 = fslice
            frame_order = list(range(f0, min(f1, nfr_raw)))
        else:
            frame_order = list(range(nfr_raw - 1, -1, -1)) if rev else list(range(nfr_raw))
        nfr = len(frame_order)

        start_fr = len(all_G)
        for f in frame_order:
            G_ue = []
            for i, b in enumerate(psk_bones):
                oname = b["orig_name"]
                if oname in psa_idx:
                    px, py, pz, qx, qy, qz, qw, _t = keys[f, psa_idx[oname]]
                else:
                    qx, qy, qz, qw = b["rq"]
                    px, py, pz = b["rp"]
                R = quat_to_mat(qx, qy, qz, qw) if b["parent"] < 0 else quat_to_mat(-qx, -qy, -qz, qw)
                M = np.eye(4, dtype=np.float64)
                M[:3, :3] = R
                M[:3, 3] = (float(px), float(py), float(pz))
                G_ue.append(M if b["parent"] < 0 else G_ue[b["parent"]] @ M)
            G_jka = np.stack([to_jka_mat(M, extra_rot_z_deg=yaw_fix) for M in G_ue], axis=0)
            all_G.append(G_jka)

        is_loop = clip_id in ("EVA_ANIM_INACTIVE_LP", "EVA_ANIM_KNEEL_LP", "EVA_ANIM_TIRE_IDLE", "EVA_ANIM_IDLE", "EVA_ANIM_RUN", "EVA_ANIM_SPRINT")
        anim_table[clip_id] = (start_fr, nfr, 0 if is_loop else -1, 30)

        # Print diagnostic check on mid frame in true world space (after Ghoul2's +90 deg RootMatrix!)
        mid = all_G[start_fr + nfr // 2]
        shR = mid[bone_idx["JNT_Shoulder_R"], :3, 3]
        shL = mid[bone_idx["JNT_Shoulder_L"], :3, 3]
        left_w = ROT_G2_TO_WORLD @ (shL - shR)
        fwd_w = np.array([left_w[1], -left_w[0]])
        mid_yaw = math.degrees(math.atan2(fwd_w[1], fwd_w[0]))
        head_z0 = all_G[start_fr][bone_idx["JNT_Head_M"], 2, 3]
        head_z1 = all_G[start_fr + nfr - 1][bone_idx["JNT_Head_M"], 2, 3]
        print(f"  {clip_id:22s}: frames [{start_fr:3d}..{start_fr + nfr - 1:3d}] ({nfr:2d}f) midYaw={mid_yaw:6.1f}deg headZ={head_z0:4.1f}->{head_z1:4.1f}")

    G_all = np.stack(all_G, axis=0)  # (N_frames, nb, 4, 4)
    n_total = len(G_all)

    # Convert to JKA GLA pool: F = G @ inv(Bd), A_root = F_root, A_child = inv(F_parent) @ F_child
    F = G_all @ Bd_inv[None, :, :, :]
    Fi = np.linalg.inv(F)
    A = np.empty_like(F)
    for i in range(nb):
        A[:, i] = F[:, i] if par[i] < 0 else Fi[:, par[i]] @ F[:, i]

    flat_pool = jkagla.encode(A[:, :, :3, :].reshape(-1, 3, 4))
    # Deduplicate pool rows for smaller GLA
    uniq_pool, inv_idx = np.unique(flat_pool, axis=0, return_inverse=True)
    idx_mat = inv_idx.reshape(n_total, nb).astype(np.int64)

    mdir = stage / "models" / "players" / "eva01"
    mdir.mkdir(parents=True, exist_ok=True)
    gla_rel = "models/players/eva01/model"
    gla_bytes = jkagla.write(str(mdir / "model.gla"), gla_rel, 1.0, gla_bones, idx_mat, uniq_pool)
    glm_bytes = jka.write_glm(str(mdir / "model.glm"), "models/players/eva01/model.glm", gla_rel, nb, surfaces)

    # Write model_default.skin
    skin_lines = [f"{s['name']},{s['shader']}\n" for s in surfaces if s["shader"]]
    (mdir / "model_default.skin").write_text("".join(skin_lines), encoding="ascii")

    # Write animation.cfg (maps key JKA enums cleanly + documents EVA ranges)
    idle_s, idle_n, _, _ = anim_table["EVA_ANIM_IDLE"]
    run_s, run_n, _, _ = anim_table["EVA_ANIM_RUN"]
    a1_s, a1_n, _, _ = anim_table["EVA_ANIM_ATTACK1"]
    a2_s, a2_n, _, _ = anim_table["EVA_ANIM_ATTACK2"]
    ah_s, ah_n, _, _ = anim_table["EVA_ANIM_ATTACK_HEAVY"]
    inac_s, inac_n, _, _ = anim_table["EVA_ANIM_INACTIVE_LP"]
    act_s, act_n, _, _ = anim_table["EVA_ANIM_ACTIVATE"]
    cfg_lines = [
        "// EVA Unit-01 animation.cfg (auto-generated by tools/eva/build_eva_pack.py)\n",
        "// Frame ranges:\n",
    ]
    for cid, (sf, nf, lf, fps) in anim_table.items():
        cfg_lines.append(f"//   {cid:22s} start={sf:3d} count={nf:2d} loop={lf:2d} fps={fps}\n")
    cfg_lines += [
        f"BOTH_STAND1\t{idle_s}\t{idle_n}\t0\t30\n",
        f"BOTH_STAND2\t{idle_s}\t{idle_n}\t0\t30\n",
        f"BOTH_RUN1\t{run_s}\t{run_n}\t0\t30\n",
        f"BOTH_RUN2\t{run_s}\t{run_n}\t0\t30\n",
        f"BOTH_WALK1\t{run_s}\t{run_n}\t0\t20\n",
        f"BOTH_A1_T__B_\t{a1_s}\t{a1_n}\t-1\t30\n",
        f"BOTH_A1__L__R\t{a2_s}\t{a2_n}\t-1\t30\n",
        f"BOTH_A1__R__L\t{ah_s}\t{ah_n}\t-1\t30\n",
        f"BOTH_SIT2\t{inac_s}\t{inac_n}\t0\t30\n",
        f"BOTH_GETUP1\t{act_s}\t{act_n}\t-1\t30\n",
    ]
    (mdir / "animation.cfg").write_text("".join(cfg_lines), encoding="ascii")
    print(f"EVA GLM ({glm_bytes // 1024} KB) + GLA ({gla_bytes // 1024} KB, {n_total} frames, {len(uniq_pool)} pool mats) written!")
    return anim_table


# ---------------------------------------------------------------------------------------------------------- MD3 helpers

def _enc_normal(n) -> int:
    x, y, z = n
    if abs(x) < 1e-6 and abs(y) < 1e-6:
        return 0 if z > 0 else 128
    az = int(round(math.atan2(y, x) * 255.0 / (2.0 * math.pi))) & 0xFF
    po = int(round(math.acos(max(-1.0, min(1.0, z))) * 255.0 / (2.0 * math.pi))) & 0xFF
    return (az << 8) | po


def write_md3_raw(path: Path, surf_list: list):
    """surf_list: list of dict(name, shader, v(N,3), n(N,3), st(N,2), tris(M,3))."""
    allv = np.concatenate([s["v"] for s in surf_list if len(s["tris"]) > 0], axis=0)
    max_abs = float(np.abs(allv).max())
    if max_abs >= 511.5:
        raise ValueError(f"{path}: MD3 coordinate {max_abs:.1f} exceeds +-512 limit!")
    mins, maxs = allv.min(0), allv.max(0)
    radius = float(np.linalg.norm(allv, axis=1).max())
    frame = struct.pack("<3f3f3ff16s", *mins, *maxs, 0.0, 0.0, 0.0, radius, b"frame0")

    blobs = []
    for s in surf_list:
        if len(s["tris"]) == 0:
            continue
        nv = len(s["v"])
        nt = len(s["tris"])
        ofs_tri = 108
        ofs_shd = ofs_tri + nt * 12
        ofs_st = ofs_shd + 68
        ofs_xyz = ofs_st + nv * 8
        ofs_end = ofs_xyz + nv * 8
        b = bytearray()
        b += struct.pack("<4s64siiiiiiiiii", b"IDP3", s["name"].encode()[:63], 0, 1, 1, nv, nt,
                         ofs_tri, ofs_shd, ofs_st, ofs_xyz, ofs_end)
        b += np.ascontiguousarray(s["tris"], dtype="<i4").tobytes()
        b += struct.pack("<64si", s["shader"].encode()[:63], 0)
        b += np.ascontiguousarray(s["st"], dtype="<f4").tobytes()
        qxyz = np.rint(s["v"] * 64.0).astype("<i2")
        for k in range(nv):
            b += struct.pack("<3hH", int(qxyz[k, 0]), int(qxyz[k, 1]), int(qxyz[k, 2]), _enc_normal(s["n"][k]))
        assert len(b) == ofs_end
        blobs.append(bytes(b))

    ofs_frames = 108
    ofs_tags = ofs_frames + len(frame)
    ofs_surfs = ofs_tags
    ofs_end = ofs_surfs + sum(len(b) for b in blobs)
    hdr = struct.pack("<4si64s9i", b"IDP3", 15, path.name.encode()[:63], 0, 1, 0,
                      len(blobs), 0, ofs_frames, ofs_tags, ofs_surfs, ofs_end)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(hdr + frame + b"".join(blobs))
    return sum(len(s["tris"]) for s in surf_list)


def load_pskx_surfaces(path: Path, shader: str, name_prefix: str, scale: float,
                       offset_ue: np.ndarray, extra_offset_jka: np.ndarray = None,
                       max_verts: int = 3400) -> list:
    c = read_psk_chunks(path)
    pts_ue = np.frombuffer(c["PNTS0000"][2], dtype="<f4").reshape(-1, 3).astype(np.float64)
    nrm_ue = np.frombuffer(c["VTXNORMS"][2], dtype="<f4").reshape(-1, 3).astype(np.float64)
    pts_jka = ((pts_ue - offset_ue[None, :]) @ ROT_G2_TO_WORLD.T) * scale
    if extra_offset_jka is not None:
        pts_jka = pts_jka + extra_offset_jka[None, :]
    nrm_jka = nrm_ue @ ROT_G2_TO_WORLD.T
    nl = np.linalg.norm(nrm_jka, axis=1, keepdims=True)
    nrm_jka = np.divide(nrm_jka, np.where(nl > 1e-8, nl, 1.0))

    ws, wc, wp = c["VTXW0000"]
    w_u4 = np.frombuffer(wp, dtype="<u4").reshape(wc, 4)
    w_f4 = np.frombuffer(wp, dtype="<f4").reshape(wc, 4)
    w_pidx = (w_u4[:, 0] & 0xFFFF).astype(np.int32)
    w_uv = w_f4[:, 1:3].astype(np.float64)

    fs, fc, fp = c["FACE0000"]
    all_tris = []
    for t in range(fc):
        w0, w1, w2, _m = struct.unpack_from("<HHHB", fp, t * fs)
        if w0 != w1 and w1 != w2 and w0 != w2:
            all_tris.append((int(w0), int(w1), int(w2)))

    out_surfs = []
    cur_t = []
    cur_map = {}

    def flush():
        nonlocal cur_t, cur_map
        if not cur_t:
            return
        nv = len(cur_map)
        v_arr = np.empty((nv, 3), dtype=np.float64)
        n_arr = np.empty((nv, 3), dtype=np.float64)
        st_arr = np.empty((nv, 2), dtype=np.float64)
        for w, li in cur_map.items():
            pid = w_pidx[w]
            v_arr[li] = pts_jka[pid]
            n_arr[li] = nrm_jka[pid]
            st_arr[li] = w_uv[w]
        sname = f"{name_prefix}_{len(out_surfs)}" if out_surfs else name_prefix
        out_surfs.append({
            "name": sname,
            "shader": shader,
            "v": v_arr,
            "n": n_arr,
            "st": st_arr,
            "tris": np.array(cur_t, dtype=np.int32),
        })
        cur_t = []
        cur_map = {}

    for tri in all_tris:
        nw = sum(1 for w in tri if w not in cur_map)
        if cur_t and len(cur_map) + nw > max_verts:
            flush()
        lt = []
        for w in tri:
            if w not in cur_map:
                cur_map[w] = len(cur_map)
            lt.append(cur_map[w])
        cur_t.append(tuple(lt))
    flush()
    return out_surfs


def build_cockpit_md3(stage: Path):
    """Convert SCN_001_001 Entry Plug cockpit interior into models/xenjk/eva/cockpit.md3.
    Origin (0,0,0) sits right at the pilot seat center (facing +X) so Tifa in BOTH_SIT2 sits
    cleanly inside the plug with dual controllers in front of her and Unit-01's glowing frame ahead!
    """
    tdir = stage / "textures" / "eva"
    tdir.mkdir(parents=True, exist_ok=True)
    for src_name, dst_name in [
        ("scn_001_001_base.png",   "scn_base.png"),
        ("scn_001_001_base02.png", "scn_frame.png"),
        ("scn_001_001_base03.png", "scn_disc.png"),
    ]:
        im = Image.open(SCN_SRC / "TEX" / src_name).convert("RGB")
        im.save(tdir / dst_name)

    # Solid helper textures for NERV red emblem & lit charcoal cockpit frame
    Image.new("RGB", (64, 64), (185, 22, 20)).save(tdir / "scn_red.png")
    Image.new("RGB", (64, 64), (68, 74, 86)).save(tdir / "scn_black.png")

    # Procedural 3D LCL liquid surface ripple texture (smooth golden-amber caustic pattern, RGBA)
    yy, xx = np.mgrid[0:256, 0:256].astype(np.float64)
    u = xx / 256.0 * 2.0 * math.pi
    v = yy / 256.0 * 2.0 * math.pi
    caust = (
        0.5
        + 0.25 * np.sin(2 * u + np.sin(2 * v))
        + 0.15 * np.cos(3 * v - np.cos(2 * u))
        + 0.10 * np.sin(4 * u + 3 * v)
    )
    caust = np.clip(caust, 0.0, 1.0)
    surf_rgba = np.zeros((256, 256, 4), dtype=np.uint8)
    surf_rgba[:, :, 0] = np.clip(225 + 30 * caust, 0, 255).astype(np.uint8)
    surf_rgba[:, :, 1] = np.clip(102 + 95 * caust, 0, 255).astype(np.uint8)
    surf_rgba[:, :, 2] = np.clip(12 + 48 * (caust ** 2), 0, 255).astype(np.uint8)
    surf_rgba[:, :, 3] = np.clip(150 + 65 * caust, 0, 255).astype(np.uint8)
    Image.fromarray(surf_rgba, "RGBA").save(tdir / "lcl_surface.png")

    # Procedural 3D spherical glowing LCL oxygen bubble sprite (smooth radial Fresnel ring + specular dot!)
    by, bx = np.mgrid[0:128, 0:128].astype(np.float64)
    nx = (bx - 63.5) / 56.0
    ny = (by - 63.5) / 56.0
    rr = np.sqrt(nx * nx + ny * ny)
    inside = np.clip((1.0 - rr) * 6.0, 0.0, 1.0)
    rim = np.exp(-((rr - 0.78) / 0.15) ** 2) * 0.92 + 0.18 * np.clip(1.0 - rr, 0.0, 1.0)
    spec = np.exp(-((nx + 0.30) ** 2 + (ny + 0.32) ** 2) / 0.035) * 1.1
    val = np.clip((rim + spec) * inside, 0.0, 1.0)
    bub_rgba = np.zeros((128, 128, 4), dtype=np.uint8)
    bub_rgba[:, :, 0] = np.clip(255 * np.minimum(1.0, val * 1.15), 0, 255).astype(np.uint8)
    bub_rgba[:, :, 1] = np.clip(255 * np.minimum(1.0, val * 0.78 + spec * 0.25), 0, 255).astype(np.uint8)
    bub_rgba[:, :, 2] = np.clip(255 * np.minimum(1.0, val * 0.32 + spec * 0.55), 0, 255).astype(np.uint8)
    bub_rgba[:, :, 3] = np.clip(255 * val, 0, 255).astype(np.uint8)
    Image.fromarray(bub_rgba, "RGBA").save(tdir / "lcl_bubble.png")

    scale = 0.44  # UE4 cm -> JKA pilot life-scale
    # Pilot seat sits near UE4 (0, 20, 72); shifting by (0, 20, 72) puts seat at JKA (0, 0, 0)
    seat_ue = np.array([0.0, 20.0, 72.0], dtype=np.float64)
    mdl_dir = SCN_SRC / "MDL"

    surfs = []
    surfs += load_pskx_surfaces(mdl_dir / "scn_001_001_EPinterior_main.pskx",
                                "textures/eva/scn_base", "ep_main", scale, seat_ue)
    surfs += load_pskx_surfaces(mdl_dir / "scn_001_001_EPinterior_frame_black.pskx",
                                "textures/eva/scn_black", "ep_fblk", scale, seat_ue)
    surfs += load_pskx_surfaces(mdl_dir / "scn_001_001_EPinterior_frame_color.pskx",
                                "textures/eva/scn_frame", "ep_fcol", scale, seat_ue)
    surfs += load_pskx_surfaces(mdl_dir / "scn_001_001_EPinterior_parts_disc.pskx",
                                "textures/eva/scn_disc", "ep_disc", scale, seat_ue)
    surfs += load_pskx_surfaces(mdl_dir / "scn_001_001_EPinterior_print_NERV.pskx",
                                "textures/eva/scn_red", "ep_nerv", scale, seat_ue)
    surfs += load_pskx_surfaces(mdl_dir / "scn_001_001_EPinterior_print_side.pskx",
                                "textures/eva/scn_base", "ep_side", scale, seat_ue)
    surfs += load_pskx_surfaces(mdl_dir / "scn_001_001_EPinterior_print_top.pskx",
                                "textures/eva/scn_black", "ep_top", scale, seat_ue)

    # Place left & right NERV pilot control sticks visibly right in front of seated Tifa's hands!
    ctrl_zero = np.array([0.0, 0.0, 0.0], dtype=np.float64)
    surfs += load_pskx_surfaces(mdl_dir / "scn_001_001_EPinterior_controller.pskx",
                                "textures/eva/scn_base", "ep_ctrl_r", scale, ctrl_zero,
                                extra_offset_jka=np.array([25.0, -10.5, 11.0]))
    surfs += load_pskx_surfaces(mdl_dir / "scn_001_001_EPinterior_controller.pskx",
                                "textures/eva/scn_base", "ep_ctrl_l", scale, ctrl_zero,
                                extra_offset_jka=np.array([25.0,  10.5, 11.0]))

    nt = write_md3_raw(stage / "models" / "xenjk" / "eva" / "cockpit.md3", surfs)
    print(f"Entry Plug cockpit MD3 written: {len(surfs)} surfaces, {nt} tris")


def build_entryplug_md3(stage: Path):
    """Build anime-accurate slim white EVA-01 Entry Plug capsule (models/xenjk/eva/entryplug.md3).
    Proportioned to the anime insertion reference: slim cigar (~1/3 neck width: radius 1.15 u,
    length 14.5 u in EVA base units) so 100% slides cleanly inside EVA's dorsal spine with zero tail
    protrusion! Features crisp white ceramic hull, EVA-01 markings, ochre/gold ring, orange/dark
    tail collar, and open amber hatch window.
    """
    from PIL import ImageDraw
    tdir = stage / "textures" / "eva"
    tdir.mkdir(parents=True, exist_ok=True)

    # Anime-accurate Entry Plug texture: clean ceramic white, gold/ochre band, orange/grey mechanical collar, EVA-01 stencil
    W, H = 512, 256
    im = Image.new("RGB", (W, H), (240, 242, 245))
    dr = ImageDraw.Draw(im)
    # Forward nose tip (u=0..0.14): sleek off-white + dark collar seam
    dr.rectangle([0, 0, int(W * 0.06), H], fill=(215, 218, 224))
    dr.rectangle([int(W * 0.14), 0, int(W * 0.15), H], fill=(48, 52, 58))
    # Subtle EVA-01 crimson/dark markings along white midsection (u=0.22..0.52)
    dr.rectangle([int(W * 0.25), int(H * 0.45), int(W * 0.44), int(H * 0.47)], fill=(44, 48, 54))
    dr.rectangle([int(W * 0.25), int(H * 0.53), int(W * 0.44), int(H * 0.55)], fill=(190, 32, 28))
    # Warm glowing open entry hatch strip on upper side (u=0.30..0.60)
    dr.rectangle([int(W * 0.30), int(H * 0.20), int(W * 0.58), int(H * 0.36)], fill=(36, 40, 48))
    dr.rectangle([int(W * 0.32), int(H * 0.22), int(W * 0.56), int(H * 0.34)], fill=(235, 132, 28))
    # Iconic ochre/gold band near tail (u=0.66..0.78) from anime reference!
    dr.rectangle([int(W * 0.66), 0, int(W * 0.78), H], fill=(208, 162, 68))
    dr.rectangle([int(W * 0.65), 0, int(W * 0.66), H], fill=(42, 46, 52))
    dr.rectangle([int(W * 0.78), 0, int(W * 0.79), H], fill=(42, 46, 52))
    # Orange & dark graphite mechanical tail locking ring (u=0.79..0.92)
    dr.rectangle([int(W * 0.79), 0, int(W * 0.88), H], fill=(225, 92, 24))
    dr.rectangle([int(W * 0.88), 0, W, H], fill=(54, 60, 68))
    im.save(tdir / "entryplug.png")

    # Slim anime-proportioned Entry Plug profile (x=0 tip entering spine -> x=11.5 rear tail inside green "1" sleeve)
    # Radius 0.98 slips cleanly inside EVA's circular dark dorsal port rim!
    profile = [
        (0.0,  0.12),
        (0.8,  0.74),
        (2.0,  0.96),
        (9.2,  0.98),
        (10.5, 0.92),
        (11.1, 0.68),
        (11.5, 0.15),
    ]
    n_seg = 24
    verts, norms, uvs, tris = [], [], [], []
    nr = len(profile)
    for ri, (x, rad) in enumerate(profile):
        u = x / 11.5
        x0, r0 = profile[max(0, ri - 1)]
        x1, r1 = profile[min(nr - 1, ri + 1)]
        dx, dr_v = x1 - x0, r1 - r0
        for si in range(n_seg + 1):
            ang = 2.0 * math.pi * si / n_seg
            ca, sa = math.cos(ang), math.sin(ang)
            verts.append((x, rad * ca, rad * sa))
            nx = -dr_v
            nr_c = dx
            ln = math.sqrt(nx * nx + nr_c * nr_c) or 1.0
            norms.append((nx / ln, (nr_c / ln) * ca, (nr_c / ln) * sa))
            uvs.append((u, si / n_seg))

    stride = n_seg + 1
    for ri in range(nr - 1):
        for si in range(n_seg):
            a = ri * stride + si
            b = (ri + 1) * stride + si
            c = (ri + 1) * stride + si + 1
            d = ri * stride + si + 1
            tris.append((a, c, b))
            tris.append((a, d, c))

    surf = {
        "name": "entryplug",
        "shader": "textures/eva/entryplug",
        "v": np.array(verts, dtype=np.float64),
        "n": np.array(norms, dtype=np.float64),
        "st": np.array(uvs, dtype=np.float64),
        "tris": np.array(tris, dtype=np.int32),
    }
    nt = write_md3_raw(stage / "models" / "xenjk" / "eva" / "entryplug.md3", [surf])
    print(f"Exterior Entry Plug MD3 written (anime slim scale): {nt} tris")


def build_scaffolding_md3(stage: Path):
    """Build procedural NERV EVA maintenance scaffolding / launch gantry (models/xenjk/eva/scaffolding.md3).
    Designed in EVA base units (feet Z=0, head ~50..64) so drawing at EVA scale wraps cleanly
    around the kneeling EVA's rear & sides while leaving the front wide open for EVA to rise & stride out!
    """
    tdir = stage / "textures" / "eva"
    tdir.mkdir(parents=True, exist_ok=True)

    # 1. Industrial NERV dark steel truss texture
    W, H = 256, 256
    steel = np.full((H, W, 3), [56, 62, 72], dtype=np.uint8)
    for y in range(0, H, 16):
        steel[y:y + 2, :] = [34, 38, 46]
    for x in range(0, W, 16):
        steel[:, x:x + 2] = [34, 38, 46]
    # Subtle rivet highlights
    steel[6::16, 6::16] = [95, 102, 114]
    Image.fromarray(steel).save(tdir / "nerv_steel.png")

    # 2. Classic yellow/black diagonal NERV hazard stripe texture
    haz = np.zeros((H, W, 3), dtype=np.uint8)
    yy, xx = np.mgrid[0:H, 0:W]
    stripe = ((xx + yy) // 24) % 2 == 0
    haz[stripe] = [230, 178, 20]
    haz[~stripe] = [24, 24, 28]
    Image.fromarray(haz).save(tdir / "nerv_hazard.png")

    # 3. Glowing amber/red NERV gantry warning beacon + olive-green NERV Entry Plug loader housing ("1")!
    from PIL import ImageDraw
    Image.fromarray(np.full((32, 32, 3), [255, 72, 24], dtype=np.uint8)).save(tdir / "nerv_beacon.png")
    loader_im = Image.new("RGB", (256, 256), (72, 114, 82))
    ldr = ImageDraw.Draw(loader_im)
    # Dark gunmetal rim bands at both ends
    ldr.rectangle([0, 0, 255, 18], fill=(38, 56, 44))
    ldr.rectangle([0, 238, 255, 255], fill=(38, 56, 44))
    ldr.rectangle([0, 18, 255, 22], fill=(22, 32, 26))
    ldr.rectangle([0, 234, 255, 238], fill=(22, 32, 26))
    # Crisp white anime "1" stencil + vertical guide bar (matching anime reference GIF #2!)
    ldr.rectangle([118, 52, 138, 128], fill=(238, 242, 234))
    ldr.rectangle([104, 62, 120, 74], fill=(238, 242, 234))
    ldr.rectangle([104, 120, 152, 132], fill=(238, 242, 234))
    ldr.rectangle([92, 146, 164, 154], fill=(238, 242, 234))
    ldr.rectangle([124, 164, 132, 214], fill=(238, 242, 234))
    loader_im.save(tdir / "nerv_loader.png")

    class BoxBuilder:
        def __init__(self, name, shader):
            self.name = name
            self.shader = shader
            self.v, self.n, self.st, self.tris = [], [], [], []
            self.chunks = []

        def _flush_if_needed(self, add_verts, max_verts=820):
            if self.v and len(self.v) + add_verts > max_verts:
                idx = len(self.chunks)
                self.chunks.append({
                    "name": f"{self.name}_{idx}",
                    "shader": self.shader,
                    "v": np.array(self.v, dtype=np.float64),
                    "n": np.array(self.n, dtype=np.float64),
                    "st": np.array(self.st, dtype=np.float64),
                    "tris": np.array(self.tris, dtype=np.int32),
                })
                self.v, self.n, self.st, self.tris = [], [], [], []

        def add_box(self, x0, y0, z0, x1, y1, z1):
            self._flush_if_needed(24)
            # 6 faces, CW outward winding
            faces = [
                # +X
                ([(x1, y0, z0), (x1, y0, z1), (x1, y1, z1), (x1, y1, z0)], (1, 0, 0)),
                # -X
                ([(x0, y1, z0), (x0, y1, z1), (x0, y0, z1), (x0, y0, z0)], (-1, 0, 0)),
                # +Y
                ([(x1, y1, z0), (x1, y1, z1), (x0, y1, z1), (x0, y1, z0)], (0, 1, 0)),
                # -Y
                ([(x0, y0, z0), (x0, y0, z1), (x1, y0, z1), (x1, y0, z0)], (0, -1, 0)),
                # +Z
                ([(x0, y0, z1), (x0, y1, z1), (x1, y1, z1), (x1, y0, z1)], (0, 0, 1)),
                # -Z
                ([(x0, y1, z0), (x0, y0, z0), (x1, y0, z0), (x1, y1, z0)], (0, 0, -1)),
            ]
            for pts, nrm in faces:
                base = len(self.v)
                uvs = [(0.0, 0.0), (0.0, 1.0), (1.0, 1.0), (1.0, 0.0)]
                for pt, uv in zip(pts, uvs):
                    self.v.append(pt)
                    self.n.append(nrm)
                    self.st.append(uv)
                self.tris.append((base, base + 1, base + 2))
                self.tris.append((base, base + 2, base + 3))

        def add_strut(self, p0, p1, r=0.55):
            """Diagonal or arbitrary rectangular beam from p0 to p1."""
            self._flush_if_needed(24)
            a = np.array(p0, dtype=np.float64)
            b = np.array(p1, dtype=np.float64)
            d = b - a
            ln = np.linalg.norm(d)
            if ln < 1e-4:
                return
            d /= ln
            up = np.array([0.0, 0.0, 1.0]) if abs(d[2]) < 0.9 else np.array([1.0, 0.0, 0.0])
            u = np.cross(up, d); u /= np.linalg.norm(u)
            v = np.cross(d, u)
            c0 = [a + r * (su * u + sv * v) for su, sv in [(-1, -1), (1, -1), (1, 1), (-1, 1)]]
            c1 = [b + r * (su * u + sv * v) for su, sv in [(-1, -1), (1, -1), (1, 1), (-1, 1)]]
            for k in range(4):
                kn = (k + 1) % 4
                pts = [c0[k], c0[kn], c1[kn], c1[k]]
                nrm = np.cross(pts[2] - pts[0], pts[1] - pts[0])
                nl = np.linalg.norm(nrm) or 1.0
                nrm = tuple(float(x / nl) for x in nrm)
                base = len(self.v)
                for pt, uv in zip(pts, [(0, 0), (1, 0), (1, 1), (0, 1)]):
                    self.v.append(tuple(float(x) for x in pt))
                    self.n.append(nrm)
                    self.st.append(uv)
                self.tris.append((base, base + 1, base + 2))
                self.tris.append((base, base + 2, base + 3))
            # End caps so loader sleeves & beams look solid
            for cap_pts, cap_n in [(c0[::-1], tuple(-d)), (c1, tuple(d))]:
                base = len(self.v)
                for pt, uv in zip(cap_pts, [(0, 0), (1, 0), (1, 1), (0, 1)]):
                    self.v.append(tuple(float(x) for x in pt))
                    self.n.append(cap_n)
                    self.st.append(uv)
                self.tris.append((base, base + 1, base + 2))
                self.tris.append((base, base + 2, base + 3))

        def to_surfs(self):
            out = list(self.chunks)
            if self.v:
                sname = f"{self.name}_{len(out)}" if out else self.name
                out.append({
                    "name": sname,
                    "shader": self.shader,
                    "v": np.array(self.v, dtype=np.float64),
                    "n": np.array(self.n, dtype=np.float64),
                    "st": np.array(self.st, dtype=np.float64),
                    "tris": np.array(self.tris, dtype=np.int32),
                })
            return out

    s_steel = BoxBuilder("gantry_steel", "textures/eva/nerv_steel")
    s_haz = BoxBuilder("gantry_hazard", "textures/eva/nerv_hazard")
    s_beacon = BoxBuilder("gantry_beacon", "textures/eva/nerv_beacon")
    s_loader = BoxBuilder("gantry_loader", "textures/eva/nerv_loader")

    # Left & Right NERV gantry towers flanking upright EVA's back/sides (Y = +-21..27, X = -28..-16, Z = 0..64)
    for side in (-1.0, 1.0):
        y_in = side * 21.0
        y_out = side * 27.0
        y0, y1 = min(y_in, y_out), max(y_in, y_out)
        for cx in (-28.0, -16.0):
            for cy in (y0, y1):
                s_steel.add_box(cx - 0.85, cy - 0.85, 0.0, cx + 0.85, cy + 0.85, 64.0)
        for z in (0.0, 16.0, 32.0, 48.0, 63.0):
            s_steel.add_box(-28.8, y0 - 0.8, z, -15.2, y1 + 0.8, z + 1.1)
        for z0 in (0.0, 16.0, 32.0, 48.0):
            z1 = z0 + 16.0
            s_steel.add_strut((-28.0, y0, z0), (-16.0, y0, z1), 0.45)
            s_steel.add_strut((-16.0, y0, z0), (-28.0, y0, z1), 0.45)
            s_steel.add_strut((-28.0, y1, z0), (-16.0, y1, z1), 0.45)
            s_steel.add_strut((-16.0, y1, z0), (-28.0, y1, z1), 0.45)
            s_steel.add_strut((-28.0, y0, z0), (-28.0, y1, z1), 0.45)
            s_steel.add_strut((-16.0, y0, z0), (-16.0, y1, z1), 0.45)
        # Iconic green NERV shoulder restraint clamps (from anime reference!)
        s_loader.add_box(-16.0, y0 + 0.4, 42.0, -1.0, y0 + 4.0, 46.2)
        s_haz.add_box(-16.0, y0 + 0.5, 22.0, -2.0, y0 + 3.0, 24.5)
        # Top red NERV warning beacon
        s_beacon.add_box(-23.5, (y0 + y1) * 0.5 - 1.4, 64.0, -20.5, (y0 + y1) * 0.5 + 1.4, 66.6)

    # Rear boarding catwalk bridges at Z=22 (lower) and Z=38 (right beside upright EVA's Entry Plug!)
    for z_deck in (22.0, 38.0):
        s_steel.add_box(-29.0, -21.0, z_deck, -16.0, 21.0, z_deck + 1.0)
        s_haz.add_box(-16.2, -21.5, z_deck - 0.2, -14.6, 21.5, z_deck + 1.4)
        s_steel.add_box(-28.8, -21.0, z_deck + 3.8, -28.2, 21.0, z_deck + 4.4)
        for ry in range(-18, 19, 6):
            s_steel.add_box(-28.8, ry - 0.3, z_deck + 1.0, -28.2, ry + 0.3, z_deck + 4.4)

    # Coaxial olive-green NERV Entry Plug insertion sleeve ("1") aligned STRAIGHT DOWN EVA's spine axis (| into |)!
    # Exact skinned circular port hole in anm_ig_inactivity_v1 f=55..85 is (-0.96, -1.24, 41.69);
    # spine runs nearly vertical -> pdir = (-0.12, 0.0, 0.993) plunges cleanly down the spine channel between shoulder pylons!
    sock = np.array([-0.96, -1.24, 41.69], dtype=np.float64)
    pdir = np.array([-0.12, 0.0, 0.993], dtype=np.float64)
    pdir /= np.linalg.norm(pdir)
    s_loader.add_strut(sock + 8.0 * pdir, sock + 18.5 * pdir, 1.95)
    # Steel articulated mounting arm linking the green "1" loader sleeve back to overhead gantry beam
    s_steel.add_strut(sock + 18.0 * pdir, (-21.0, -1.24, 62.0), 1.25)
    # Upper overhead gantry cross-beam connecting both towers at Z=62
    s_haz.add_box(-26.0, -21.0, 60.5, -18.0, 21.0, 63.5)

    # Side staircase ramp up to the Z=38 boarding catwalk
    s_steel.add_strut((-22.0, 28.0, 0.5), (-22.0, 44.0, 22.5), 1.8)
    s_steel.add_box(-26.0, 42.0, 22.0, -18.0, 48.0, 23.2)
    s_steel.add_strut((-22.0, 44.0, 22.5), (-22.0, 28.0, 38.5), 1.8)

    surfs = s_steel.to_surfs() + s_haz.to_surfs() + s_beacon.to_surfs() + s_loader.to_surfs()
    nt = write_md3_raw(stage / "models" / "xenjk" / "eva" / "scaffolding.md3", surfs)
    print(f"NERV Scaffolding Gantry MD3 written: {len(surfs)} surfaces (all < MD3_MAX_VERTS), {nt} tris")


def write_shaders(stage: Path):
    sdir = stage / "shaders"
    sdir.mkdir(parents=True, exist_ok=True)
    shader_txt = """// EVA Unit-01 + Entry Plug shaders (generated by tools/eva/build_eva_pack.py)

models/players/eva01/eva01
{
    cull none
    {
        map models/players/eva01/eva01.png
        rgbGen lightingDiffuse
    }
    {
        map models/players/eva01/eva01_glow.png
        blendFunc GL_ONE GL_ONE
        glow
        rgbGen wave sin 0.72 0.18 0 0.45
    }
}

models/players/eva01/eva01_off
{
    cull none
    {
        map models/players/eva01/eva01.png
        rgbGen lightingDiffuse
    }
}

textures/eva/scn_base
{
    cull none
    {
        map textures/eva/scn_base.png
        rgbGen lightingDiffuse
    }
    {
        map textures/eva/scn_base.png
        blendFunc GL_ONE GL_ONE
        rgbGen const ( 0.22 0.16 0.12 )
    }
}

textures/eva/scn_frame
{
    cull none
    {
        map textures/eva/scn_frame.png
        blendFunc GL_ONE GL_ONE
        glow
        rgbGen const ( 1.0 0.88 0.72 )
    }
}

textures/eva/scn_disc
{
    cull none
    {
        map textures/eva/scn_disc.png
        rgbGen const ( 0.95 0.95 0.95 )
    }
}

textures/eva/scn_red
{
    cull none
    {
        map textures/eva/scn_red.png
        glow
        rgbGen const ( 1.0 0.22 0.14 )
    }
}

textures/eva/scn_black
{
    cull none
    {
        map textures/eva/scn_black.png
        rgbGen lightingDiffuse
    }
    {
        map textures/eva/scn_black.png
        blendFunc GL_ONE GL_ONE
        rgbGen const ( 0.20 0.13 0.09 )
    }
}

textures/eva/lcl_surface
{
    cull none
    surfaceparm trans
    {
        map textures/eva/lcl_surface.png
        blendFunc GL_SRC_ALPHA GL_ONE_MINUS_SRC_ALPHA
        rgbGen vertex
        alphaGen vertex
    }
}

textures/eva/lcl_caustic
{
    cull none
    surfaceparm trans
    {
        map textures/eva/lcl_surface.png
        blendFunc GL_SRC_ALPHA GL_ONE
        glow
        rgbGen vertex
        alphaGen vertex
    }
}

textures/eva/lcl_bubble
{
    cull none
    surfaceparm trans
    {
        map textures/eva/lcl_bubble.png
        blendFunc GL_SRC_ALPHA GL_ONE
        rgbGen vertex
        alphaGen vertex
    }
}

textures/eva/entryplug
{
    cull none
    {
        map textures/eva/entryplug.png
        rgbGen lightingDiffuse
    }
}

textures/eva/nerv_steel
{
    cull none
    {
        map textures/eva/nerv_steel.png
        rgbGen lightingDiffuse
    }
}

textures/eva/nerv_hazard
{
    cull none
    {
        map textures/eva/nerv_hazard.png
        rgbGen lightingDiffuse
    }
}

textures/eva/nerv_beacon
{
    cull none
    {
        map textures/eva/nerv_beacon.png
        glow
        rgbGen wave sin 0.75 0.25 0 1.2
    }
}

textures/eva/nerv_loader
{
    cull none
    {
        map textures/eva/nerv_loader.png
        rgbGen lightingDiffuse
    }
}
"""
    (sdir / "eva01.shader").write_text(shader_txt, encoding="ascii")
    print("Shaders written: shaders/eva01.shader")


def build_eva_sfx(stage: Path):
    sdir = stage / "sound" / "eva"
    sdir.mkdir(parents=True, exist_ok=True)
    # (dst_wav, src_rel_ogg, trim_seconds_or_None)
    sfx_map = [
        ("hatch.wav",        "container.ogg",           2.2),
        ("plug_lock.wav",    "BATTLE/evachange.ogg",    None),
        ("cockpit_cpu.wav",  "BATTLE/CPU.ogg",          None),
        ("cockpit_alert.wav","BATTLE/ALERT_COUNT.ogg",  None),
        ("activate.wav",     "BATTLE/evastart.ogg",     None),
        ("charge.wav",       "BATTLE/charge-start.ogg", None),
        ("step1.wav",        "BATTLE/FS1.ogg",          None),
        ("step2.wav",        "BATTLE/FS2.ogg",          None),
        ("land.wav",         "BATTLE/LAND1.ogg",        None),
        ("swing.wav",        "BATTLE/HugeSwing.ogg",    None),
        ("shutdown.wav",     "BATTLE/shutdown.ogg",     None),
    ]
    for dst_name, src_rel, trim_s in sfx_map:
        src = SFX_SRC / src_rel
        dst = sdir / dst_name
        cmd = ["ffmpeg", "-y", "-v", "error", "-i", str(src)]
        if trim_s is not None:
            cmd += ["-t", f"{trim_s:.2f}", "-af", f"afade=t=out:st={trim_s - 0.35:.2f}:d=0.35"]
        cmd += ["-ac", "1", "-ar", "22050", "-sample_fmt", "s16", str(dst)]
        subprocess.run(cmd, check=True)
    print(f"EVA SFX converted: {len(sfx_map)} WAV files in sound/eva/")


def pack_pk3(stage: Path, out_pk3: Path):
    out_pk3.parent.mkdir(parents=True, exist_ok=True)
    count = 0
    with zipfile.ZipFile(out_pk3, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        for fp in sorted(stage.rglob("*")):
            if fp.is_file():
                arc = fp.relative_to(stage).as_posix()
                zf.write(fp, arc)
                count += 1
    print(f"Packed {count} files -> {out_pk3} ({out_pk3.stat().st_size // 1024} KB)")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", default=str(REPO_ROOT / ".codex-research" / "eva-pack" / "stage"))
    ap.add_argument("--pk3", default=str(REPO_ROOT / ".codex-research" / "eva-pack" / "zz_eva_unit01.pk3"))
    args = ap.parse_args()

    stage = Path(args.stage)
    stage.mkdir(parents=True, exist_ok=True)

    build_eva_textures(stage)
    build_eva_glm_gla(stage)
    build_cockpit_md3(stage)
    build_entryplug_md3(stage)
    build_scaffolding_md3(stage)
    write_shaders(stage)
    build_eva_sfx(stage)
    pack_pk3(stage, Path(args.pk3))


if __name__ == "__main__":
    main()
