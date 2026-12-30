"""WMB3 reader for NieR:Automata models (enough to get static geometry out).

Format was reverse-checked against wp0070.wmb (Virtuous Contract). Every offset
in the header forms a contiguous chain, which is what validates the field order:

    boneArray   0x90   + 8 bones * 88            = 0x350 = boneIndexTranslateTable
    bitt        0x350  + 0xa0                    = 0x3f0 = vertexGroupArray
    vertexArray 0x420  + 1737 * 28               ~ 0xc220 = vertexExDataArray
    exData      0xc220 + 1737 * 20               ~ 0x149e0 = faceArray
    faceArray   0x149e0+ 8016 * 4 (u32 indices)  = 0x1c720 = meshArray
    meshArray   0x1c720+ 1 * 28                  = 0x1c73c = meshGroupInfoArray

Reference for the field names: WoefulWolf/NieR2Blender2NieR (wmb/importer/wmb.py).

Vertex core record (stride 28, vertexFlags 11):
    0x00 float3 position
    0x0c ubyte4 tangent
    0x10 half2  uv
    0x14 ubyte4 boneIndices
    0x18 ubyte4 boneWeights
Vertex ExData record (stride 20, vertexFlags 11):
    0x00 half2  uv (duplicate)
    0x04 ubyte4 colour
    0x08 half3  NORMAL  (+ half pad)
    0x10 half2  uv

Faces are u32 triples. Stored normals disagree in sign with the cross product of
the stored winding, so triangles are re-wound on load (see load_mesh).

SKINNED CHARACTERS (added 2026-08-05 for A2 / pl0200)
-----------------------------------------------------
The above was reverse-checked on an 8-bone WEAPON. Characters add two things.

1. MORE THAN ONE exData LAYOUT. pl0200 carries three vertex groups at
   vertexFlags 11, 10 and 7 (exData strides 20, 16, 12). The CORE record is
   stride 28 in all three and identical, including the skin fields; only the
   exData differs. The normal's offset was located empirically, by scanning for
   an offset at which the half3 is unit length (100% of sampled vertices):

       flags 11, ex 20 -> normal at +0x08
       flags 10, ex 16 -> normal at +0x08
       flags  7, ex 12 -> normal at +0x04

2. THE SKIN INDIRECTION IS THREE DEEP, and getting it wrong silently produces a
   mesh bound to the wrong bones rather than an error:

       vertex boneIndices (4 bytes, one per influence)
         -> index into the MESH's BONESET      (mesh["bonesetIndex"])
         -> index into the model's BONEMAP
         -> index into the BONE ARRAY
         -> bone["index"] is the GAME BONE ID

   Bonesets are an array of (offset, count) pairs at bonesetOffset; the indices
   themselves are u16. Validated on pl0200: every boneset index is < boneMapCount
   (109), boneMap maxes at 112 < boneCount (114), and every sampled vertex's four
   weights sum to exactly 255.

Bone rest pose: `localPosition` is the offset from the parent and `position` is
the model-space rest position.

`localRotation` IS NOT ZERO -- an earlier version of this file said it was, and
build_a2.py believed it and built inverse bind matrices out of translations
alone. 52 of pl0100's 133 bones carry a rest rotation, and they are precisely
the arms, wrists and fingers, so the animated model came apart at the elbows and
hands while the legs and torso looked fine. The eulers compose Rz.Ry.Rx -- the
same order build_mot_clips.py measured for the .mot channels -- and with that
order the accumulated chain reproduces every bone's own stored `position` to
0.0002 mm, against 0.8-15 mm for the other five orders. See build_a2.bone_rest.
"""

import struct


HEADER_FIELDS = [
    "boneArrayOffset", "boneCount",
    "boneIndexTranslateTableOffset", "boneIndexTranslateTableSize",
    "vertexGroupArrayOffset", "vertexGroupCount",
    "meshArrayOffset", "meshCount",
    "meshGroupInfoArrayHeaderOffset", "meshGroupInfoArrayCount",
    "colTreeNodesOffset", "colTreeNodesCount",
    "boneMapOffset", "boneMapCount",
    "bonesetOffset", "bonesetCount",
    "materialArrayOffset", "materialCount",
    "meshGroupOffset", "meshGroupCount",
    "meshMaterialsOffset", "meshMaterialsCount",
    "unknownWorldDataArrayOffset", "unknownWorldDataArrayCount",
    "unknown8C",
]

VERTEX_GROUP_FIELDS = [
    "vertexArrayOffset", "vertexExDataArrayOffset", "unknown08", "unknown0C",
    "vertexStride", "vertexExDataStride", "unknown18", "unknown1C",
    "vertexCount", "vertexFlags", "faceArrayOffset", "faceCount",
]

MESH_FIELDS = [
    "vertexGroupIndex", "bonesetIndex", "vertexStart", "faceStart",
    "vertexCount", "faceCount", "triangleCount",
]

BONE_STRIDE = 88


class WMB(object):
    def __init__(self, data):
        if data[:4] != b"WMB3":
            raise ValueError("not a WMB3 file (magic %r)" % data[:4])
        self.data = data
        self.version, = struct.unpack_from("<I", data, 4)
        self.flags, = struct.unpack_from("<I", data, 0x0C)
        self.boundingBox = struct.unpack_from("<6f", data, 0x10)
        vals = struct.unpack_from("<%dI" % len(HEADER_FIELDS), data, 0x28)
        self.header = dict(zip(HEADER_FIELDS, vals))

    # -- sub tables ---------------------------------------------------------
    def vertex_groups(self):
        h, d = self.header, self.data
        out = []
        for i in range(h["vertexGroupCount"]):
            v = struct.unpack_from("<12I", d, h["vertexGroupArrayOffset"] + i * 48)
            out.append(dict(zip(VERTEX_GROUP_FIELDS, v)))
        return out

    def meshes(self):
        h, d = self.header, self.data
        out = []
        for i in range(h["meshCount"]):
            v = struct.unpack_from("<7I", d, h["meshArrayOffset"] + i * 28)
            out.append(dict(zip(MESH_FIELDS, v)))
        return out

    def bones(self):
        h, d = self.header, self.data
        out = []
        for i in range(h["boneCount"]):
            o = h["boneArrayOffset"] + i * BONE_STRIDE
            idx, parent = struct.unpack_from("<2H", d, o)
            f = struct.unpack_from("<21f", d, o + 4)
            out.append({
                "index": idx,
                "parent": -1 if parent == 0xFFFF else parent,
                "localPosition": f[0:3], "localRotation": f[3:6],
                "localScale": f[6:9],
                "position": f[9:12], "rotation": f[12:15], "scale": f[15:18],
                "tPosition": f[18:21],
            })
        return out

    def _cstring(self, off):
        end = self.data.index(b"\0", off)
        return self.data[off:end].decode("utf-8", "replace")

    def mesh_groups(self):
        """Stride 0x2C: name, bbox(6f), then two (offset, count) pairs whose
        ARRAYS ARE u16 -- material indices, then BONE-ARRAY indices (not mesh
        indices; the values run to 112 on a 36-mesh, 114-bone model). Reading
        those arrays as u32 yields packed nonsense like 5111811.

        `boundingBox` is (centre, half-extent), not (min, max).
        """
        h, d = self.header, self.data
        out = []
        for i in range(h["meshGroupCount"]):
            o = h["meshGroupOffset"] + i * 0x2C
            nameOff, = struct.unpack_from("<I", d, o)
            bbox = struct.unpack_from("<6f", d, o + 4)
            mo, mn, bo, bn = struct.unpack_from("<4I", d, o + 0x1C)
            out.append({
                "name": self._cstring(nameOff), "boundingBox": bbox,
                "materials": list(struct.unpack_from("<%dH" % mn, d, mo))
                if mn else [],
                "bones": list(struct.unpack_from("<%dH" % bn, d, bo))
                if bn else [],
            })
        return out

    def materials(self):
        """-> [{'name', 'shader', 'technique', 'textures': {slot: id}}].

        Stride 0x30. The name is at +0x08, NOT +0x04 -- read at +0x04 every
        string comes out mojibake, which is what made this table look
        unreadable. Layout, reverse-checked on pl0200 (11 materials):

            +0x00 u16 x4   shader constants (2016, 7, 5, 15 on all 11)
            +0x08 u32      -> material name      ('PL0200_Skin')
            +0x0c u32      -> shader name        ('SKN00_XXXXX')
            +0x10 u32,u32  -> technique names, count (always 1, 'Default')
            +0x18 u32,u32  -> TEXTURE SLOTS, count (1 or 7)
            +0x20 u32,u32  -> shader params block, count 2
            +0x28 u32,u32  -> float parameters, count

        Each texture-slot record is 8 bytes: u32 -> slot name ('g_AlbedoMap',
        'g_NormalMap', 'g_MaskMap', ...) and a u32 TEXTURE ID, which is the
        identifier the .wta indexes its textures by -- see texture.by_id.
        """
        h, d = self.header, self.data
        out = []
        for i in range(h["materialCount"]):
            o = h["materialArrayOffset"] + i * 0x30
            name_o, shader_o, tech_o, tech_n, tex_o, tex_n = \
                struct.unpack_from("<6I", d, o + 8)
            tex = {}
            for k in range(tex_n):
                so, tid = struct.unpack_from("<2I", d, tex_o + k * 8)
                tex[self._cstring(so)] = tid
            out.append({
                "name": self._cstring(name_o),
                "shader": self._cstring(shader_o),
                "technique": self._cstring(tech_o) if tech_n else None,
                "textures": tex,
            })
        return out

    def mesh_material_pairs(self):
        """-> the raw meshMaterials table: DISTINCT (meshGroupIndex,
        materialIndex) pairs. NOT one per mesh -- on pl0000 there are 25 for 30
        meshes and on pl0100 12 for 13, because several meshes can share a pair.
        It happens to be 36 for 36 on pl0200, which is exactly the coincidence
        that makes indexing it by mesh look correct. Use mesh_materials().
        """
        h, d = self.header, self.data
        return [struct.unpack_from("<2I", d, h["meshMaterialsOffset"] + i * 8)
                for i in range(h["meshMaterialsCount"])]

    def lods(self):
        """-> [{'name', 'level', 'start', 'batches': [...]}].

        The header field is a LOD array. Most player models carry ONE entry,
        'LOD0' -- but not all: pl000e (the cadaver) carries five, LOD0..LOD3
        plus SHADOW, and its 21 meshes are split across them, 6 + 6 + 3 + 3 + 3.
        `start` is the index of the LOD's first MESH, so batch k of a LOD
        describes mesh `start + k`. Assuming one LOD covering every mesh works
        on pl0000/pl0100/pl0200 and raises an IndexError on pl000e.

        Record: u32 nameOffset, i32 lodLevel, u32 lodStart, u32 batchOffset,
        u32 batchCount. Each batch is SIX i32 at stride 24 (not 28):

            vertexGroupIndex, meshGroupIndex, materialIndex,
            colTreeNodeIndex (-1), meshMaterialPairIndex, unknownWorldData (-1)

        The batch's OWN INDEX is the mesh index -- field 4 is the index into
        meshMaterials, which repeats whenever two meshes share a (group,
        material) pair. Checked on three models: batch k's vertexGroupIndex
        equals meshes()[k]['vertexGroupIndex'] for all 13 of pl0100, all 30 of
        pl0000 and all 36 of pl0200. Reading field 4 as the mesh index instead
        agrees on only 3 of pl0000's 30.
        """
        h, d = self.header, self.data
        out = []
        for i in range(h["meshGroupInfoArrayCount"]):
            o = h["meshGroupInfoArrayHeaderOffset"] + i * 20
            noff, lod, start, boff, bn = struct.unpack_from("<5I", d, o)
            batches = []
            for k in range(bn):
                v = struct.unpack_from("<6i", d, boff + k * 24)
                batches.append(dict(zip(("vertexGroupIndex", "meshGroupIndex",
                                         "materialIndex", "colTreeNodeIndex",
                                         "meshMaterialPairIndex", "unknown"),
                                        v)))
            out.append({"name": self._cstring(noff),
                        "level": lod if lod != 0xFFFFFFFF else -1,
                        "start": start, "batches": batches})
        return out

    def batches(self, lod=0):
        """LOD `lod`'s batch array. Kept for callers that want one level."""
        for l in self.lods():
            if l["level"] == lod:
                return l["batches"]
        return self.lods()[0]["batches"] if self.lods() else []

    def mesh_materials(self, lod=0):
        """-> {mesh index: (meshGroupIndex, materialIndex)} for one LOD level.

        Derived from batches(). Cross-checks, on pl0200 (36 meshes, 13 groups,
        11 materials):

          * the pairs reproduce each mesh group's OWN material list exactly --
            group 7 `facial_serious` lists [2, 3, 4, 9] and the four meshes
            assigned to group 7 carry materials 2, 3, 4 and 9;
          * 36/36 meshes have every skin bone they use inside the bone list of
            the group this assigns them, and for 16 of the 36 that test alone
            picks the group out uniquely.

        The containment heuristic build_a2.py used before these tables were read
        agrees on only 22 of 36 -- it cannot separate groups whose boxes nearly
        coincide (Eyelash / Eyelash_serious, facial_normal / facial_serious).
        """
        for l in self.lods():
            if l["level"] != lod:
                continue
            return {l["start"] + k: (b["meshGroupIndex"], b["materialIndex"])
                    for k, b in enumerate(l["batches"])}
        return {}

    # -- skin tables --------------------------------------------------------
    NORMAL_AT = {11: 0x08, 10: 0x08, 7: 0x04}   # exData offset, by vertexFlags

    def bone_map(self):
        h, d = self.header, self.data
        return struct.unpack_from("<%dI" % h["boneMapCount"], d, h["boneMapOffset"])

    def bonesets(self):
        """-> list of tuples of BONEMAP indices, one per boneset."""
        h, d = self.header, self.data
        out = []
        for i in range(h["bonesetCount"]):
            o, c = struct.unpack_from("<2I", d, h["bonesetOffset"] + i * 8)
            out.append(struct.unpack_from("<%dH" % c, d, o) if c else ())
        return out

    def skin_resolver(self):
        """-> f(bonesetIndex, localIndex) -> GAME BONE ID. See the docstring."""
        bmap, sets = self.bone_map(), self.bonesets()
        ids = [b["index"] for b in self.bones()]

        def resolve(boneset_index, local):
            s = sets[boneset_index]
            if local >= len(s):
                return None
            j = bmap[s[local]]
            return ids[j] if j < len(ids) else None
        return resolve

    # -- geometry -----------------------------------------------------------
    def load_mesh(self, mesh_index=0, skin=False):
        """-> (positions, normals, uvs, triangles[, joints, weights]).

        Triangles are re-wound (v0, v2, v1) so that the cross product of the
        winding agrees with the stored per-vertex normal. With skin=True the
        two extra lists are per-vertex 4-tuples: GAME BONE IDS and float
        weights summing to 1.
        """
        d = self.data
        mesh = self.meshes()[mesh_index]
        vg = self.vertex_groups()[mesh["vertexGroupIndex"]]
        stride, exstride = vg["vertexStride"], vg["vertexExDataStride"]
        flags = vg["vertexFlags"]
        if flags not in self.NORMAL_AT:
            raise NotImplementedError(
                "vertexFlags %d not mapped; known: %s"
                % (flags, sorted(self.NORMAL_AT)))
        noff = self.NORMAL_AT[flags]

        # MESH VERTEX RANGE. `vertexCount` is NOT this mesh's count -- it is the
        # EXCLUSIVE UPPER INDEX into the shared vertex group, and `vertexStart`
        # is 0 on every character mesh. A mesh owns [prev_upper, vertexCount),
        # where prev_upper is the previous mesh sharing the same vertex group.
        # Read as a count it yields ~750k vertices for a 96k-vertex model, all
        # of them skinned through the wrong boneset. Cross-checked against the
        # face index range, which must fall inside it.
        v0 = 0
        for prev in self.meshes()[:mesh_index]:
            if prev["vertexGroupIndex"] == mesh["vertexGroupIndex"]:
                v0 = max(v0, prev["vertexCount"])
        n = mesh["vertexCount"] - v0
        positions, normals, uvs = [], [], []
        joints, weights = [], []
        resolve = self.skin_resolver() if skin else None
        bs = mesh["bonesetIndex"]
        for i in range(v0, v0 + n):
            o = vg["vertexArrayOffset"] + i * stride
            positions.append(struct.unpack_from("<3f", d, o))
            uvs.append(struct.unpack_from("<2e", d, o + 16))
            e = vg["vertexExDataArrayOffset"] + i * exstride
            normals.append(struct.unpack_from("<3e", d, e + noff))
            if skin:
                bi = struct.unpack_from("<4B", d, o + 0x14)
                bw = struct.unpack_from("<4B", d, o + 0x18)
                joints.append(tuple(resolve(bs, k) for k in bi))
                s = float(sum(bw)) or 1.0
                weights.append(tuple(x / s for x in bw))

        fo = vg["faceArrayOffset"] + mesh["faceStart"] * 4
        idx = struct.unpack_from("<%dI" % mesh["faceCount"], d, fo)
        if idx and not (v0 <= min(idx) and max(idx) < mesh["vertexCount"]):
            raise ValueError(
                "mesh %d: faces index %d..%d, outside the derived vertex range "
                "%d..%d" % (mesh_index, min(idx), max(idx), v0,
                            mesh["vertexCount"]))
        tris = []
        for i in range(0, len(idx), 3):
            a, b, c = idx[i] - v0, idx[i + 1] - v0, idx[i + 2] - v0
            tris.append((a, c, b))          # re-wound, see docstring
        if skin:
            return positions, normals, uvs, tris, joints, weights
        return positions, normals, uvs, tris


def load(path):
    with open(path, "rb") as fh:
        return WMB(fh.read())


if __name__ == "__main__":
    import sys
    w = load(sys.argv[1])
    print("version 0x%x flags 0x%x" % (w.version, w.flags))
    for k in HEADER_FIELDS:
        print("  %-32s %8d  0x%x" % (k, w.header[k], w.header[k]))
    print("vertex groups:", w.vertex_groups())
    print("meshes:", w.meshes())
    print("mesh groups:", w.mesh_groups())
    print("materials:", w.materials())
    p, nn, uv, t = w.load_mesh(0)
    print("loaded %d verts / %d tris" % (len(p), len(t)))
