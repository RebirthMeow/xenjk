"""Self-contained DXT1(BC1)/DXT5(BC3) -> PNG, so the builders need no image
libraries.

NieR packs its textures as a .wta index (offsets/sizes) plus a .wtp blob that is
just DDS files concatenated. wp0070 carries three: tex0 albedo, tex1 normal,
tex2 a 1k detail/mask. We only need mip 0.

THE .wta ALSO CARRIES AN IDENTIFIER TABLE, which is how a material finds its
texture: a material's texture slots hold u32 IDs (see wmb.WMB.materials), and
the .wta's fourth table maps those IDs to slots in the offset/size tables. The
header is six table offsets after the count:

    +0x08 count       +0x0c offsets   +0x10 sizes
    +0x14 flags       +0x18 IDs       +0x1c info

Verified on pl0200: all 22 IDs are distinct, and every texture ID named by the
11 materials resolves, apart from 0x1fbc0984 (g_EnvMap / g_IrradianceMap),
which is a global environment map and lives in no character .wta.
"""

import struct
import zlib


# DXGI formats used by the loose SpecialK texture overrides in resources/.
# Each family is (TYPELESS, UNORM, UNORM_SRGB). The TYPELESS aliases are
# bit-identical in block layout to the others, and packs do ship them; leaving
# them out made the reader reject a file it can decode perfectly.
DXGI_BC1 = (70, 71, 72)
DXGI_BC3 = (76, 77, 78)
DXGI_BC7 = (97, 98, 99)

# DDS_HEADER.dwCaps2, file offset 112. DDS_HEADER_DXT10.miscFlag/arraySize sit
# at 136/140. A cubemap stores six faces back to back, each with its own mip
# chain, so "mip 0" is one sixth of the payload and a reader that does not look
# here will confidently hash 12.5% of the file. Six of the seven shipped
# character models carry one.
DDSCAPS2_CUBEMAP = 0x200
DDS_DX10_MISC_TEXTURECUBE = 0x4


def wta_tables(wta):
    """-> (count, offsets, sizes, flags, ids)."""
    if wta[:4] != b"WTB\0":
        raise ValueError("not a WTB index: %r" % wta[:4])
    count, = struct.unpack_from("<I", wta, 8)
    off_o, size_o, flag_o, id_o = struct.unpack_from("<4I", wta, 12)
    u = lambda o: struct.unpack_from("<%dI" % count, wta, o)   # noqa: E731
    return count, u(off_o), u(size_o), u(flag_o), u(id_o)


def split_wtp(wta, wtp):
    """-> [bytes] one DDS per texture, using the WTA offset/size tables."""
    _, offs, sizes, _, _ = wta_tables(wta)
    return [wtp[o:o + s] for o, s in zip(offs, sizes)]


def by_id(wta, wtp):
    """-> {texture id: DDS bytes}, for looking up a material's texture slots."""
    _, offs, sizes, _, ids = wta_tables(wta)
    return {t: wtp[o:o + s] for t, o, s in zip(ids, offs, sizes)}


def dds_info(dds):
    height, width = struct.unpack_from("<II", dds, 12)
    fourcc = dds[84:88]
    return width, height, fourcc


def dds_format(dds):
    """-> (width, height, codec, payload offset).

    The game archives use legacy DXT1/DXT5 headers. SpecialK replacement packs
    commonly use the DX10 header even for the same BC1 data, and high-resolution
    packs use BC7. Keep the distinction here so hashing and decoding agree on
    exactly where mip 0 starts.

    Refuses a cubemap or a texture array rather than silently describing it as
    a plain 2D surface. Both are slice-major, so the first mip-0-sized run of
    bytes really is slice 0 -- which is exactly why the old reader looked
    correct while covering an eighth of the file.
    """
    if len(dds) < 128 or dds[:4] != b"DDS ":
        raise ValueError("not a DDS: %r" % dds[:4])
    width, height, fourcc = dds_info(dds)
    caps2, = struct.unpack_from("<I", dds, 112)
    if caps2 & DDSCAPS2_CUBEMAP:
        raise NotImplementedError(
            "cubemap DDS (dwCaps2 0x%x): mip 0 is one of six faces, and this "
            "reader describes 2D surfaces only" % caps2)
    if fourcc == b"DXT1":
        return width, height, "bc1", 128
    if fourcc == b"DXT5":
        return width, height, "bc3", 128
    if fourcc == b"DX10":
        if len(dds) < 148:
            raise ValueError("truncated DX10 DDS header")
        dxgi, misc, arraysize = struct.unpack_from("<I4xI I", dds, 128)
        if misc & DDS_DX10_MISC_TEXTURECUBE:
            raise NotImplementedError(
                "DX10 cubemap (miscFlag 0x%x): see above" % misc)
        if arraysize > 1:
            raise NotImplementedError(
                "DX10 texture array of %d slices: mip 0 is one slice"
                % arraysize)
        if dxgi in DXGI_BC1:
            return width, height, "bc1", 148
        if dxgi in DXGI_BC3:
            return width, height, "bc3", 148
        if dxgi in DXGI_BC7:
            return width, height, "bc7", 148
        raise NotImplementedError("unsupported DXGI DDS format %d" % dxgi)
    raise NotImplementedError("only BC1/BC3/BC7 DDS supported, got %r" % fourcc)


def mip0(dds):
    """-> (width, height, codec, mip 0 bytes), or raise.

    The ONE place that decides how long mip 0 is. It exists because the length
    check used to live only in specialk_hash: decode()'s BC7 arm handed an
    unbounded slice to a native decoder, so a truncated override read past the
    buffer -- silent garbage at a small overrun (16 bytes short still returned
    a full-size image, the last block decoded from adjacent heap) and
    STATUS_ACCESS_VIOLATION with EMPTY stderr at a large one. build_mods.py
    derives its failure reason from stderr, so that surfaced as
    {"built": false, "why": []}: a texture pack vanishing with no reason given.
    """
    width, height, codec, offset = dds_format(dds)
    block = 8 if codec == "bc1" else 16
    length = ((width + 3) // 4) * ((height + 3) // 4) * block
    if len(dds) < offset + length:
        raise ValueError(
            "truncated %s DDS: mip 0 of %dx%d needs %d bytes at offset %d, "
            "file holds %d" % (codec.upper(), width, height, length, offset,
                               len(dds)))
    return width, height, codec, dds[offset:offset + length]


def _crc32c(data, crc=0):
    """The reflected CRC32C used by SpecialK/3DMigoto texture filenames."""
    poly = 0x82F63B78
    table = []
    for i in range(256):
        c = i
        for _ in range(8):
            c = (c >> 1) ^ poly if c & 1 else c >> 1
        table.append(c)
    c = crc ^ 0xFFFFFFFF
    for b in data:
        c = table[(c ^ b) & 0xFF] ^ (c >> 8)
    return c ^ 0xFFFFFFFF


def specialk_hash(dds):
    """CRC32C of mip 0, matching SpecialK/FAR injection filenames.

    Verified against the loose NieR packs in resources/: A006408A,
    87F0B90C, DB4E3F5B and CCDBA0C3 all resolve uniquely in pl0000/pl000d.
    """
    return _crc32c(mip0(dds)[3])


def decode_dxt1(dds):
    """Mip 0 only -> (width, height, RGB bytes)."""
    width, height, fourcc = dds_info(dds)
    if fourcc != b"DXT1":
        raise NotImplementedError("only DXT1 supported, got %r" % fourcc)
    data = dds[128:]
    out = bytearray(width * height * 3)
    bw, bh = (width + 3) // 4, (height + 3) // 4
    p = 0
    for by in range(bh):
        for bx in range(bw):
            c0, c1, bits = struct.unpack_from("<HHI", data, p)
            p += 8
            # RGB565 -> RGB888
            cols = []
            for c in (c0, c1):
                r = (c >> 11) & 0x1F
                g = (c >> 5) & 0x3F
                b = c & 0x1F
                cols.append((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2))
            r0, g0, b0 = cols[0]
            r1, g1, b1 = cols[1]
            if c0 > c1:
                cols.append(((2 * r0 + r1) // 3, (2 * g0 + g1) // 3, (2 * b0 + b1) // 3))
                cols.append(((r0 + 2 * r1) // 3, (g0 + 2 * g1) // 3, (b0 + 2 * b1) // 3))
            else:
                cols.append(((r0 + r1) // 2, (g0 + g1) // 2, (b0 + b1) // 2))
                cols.append((0, 0, 0))
            for py in range(4):
                y = by * 4 + py
                if y >= height:
                    continue
                row = (bits >> (py * 8)) & 0xFF
                for px in range(4):
                    x = bx * 4 + px
                    if x >= width:
                        continue
                    r, g, b = cols[(row >> (px * 2)) & 3]
                    o = (y * width + x) * 3
                    out[o] = r
                    out[o + 1] = g
                    out[o + 2] = b
    return width, height, bytes(out)


def _bc1_colours(c0, c1, opaque):
    """The four-entry palette of one BC1 colour block, as RGBA.

    `opaque` forces the c0 > c1 (four opaque colours) branch, which is what BC3
    always uses -- in BC3 the alpha lives in its own block and the colour block
    has no punch-through mode.
    """
    cols = []
    for c in (c0, c1):
        r, g, b = (c >> 11) & 0x1F, (c >> 5) & 0x3F, c & 0x1F
        cols.append((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2, 255))
    (r0, g0, b0, _), (r1, g1, b1, _) = cols
    if opaque or c0 > c1:
        cols.append(((2 * r0 + r1) // 3, (2 * g0 + g1) // 3,
                     (2 * b0 + b1) // 3, 255))
        cols.append(((r0 + 2 * r1) // 3, (g0 + 2 * g1) // 3,
                     (b0 + 2 * b1) // 3, 255))
    else:
        cols.append(((r0 + r1) // 2, (g0 + g1) // 2, (b0 + b1) // 2, 255))
        cols.append((0, 0, 0, 0))       # punch-through: index 3 is transparent
    return cols


def decode(dds):
    """Mip 0 of a BC1, BC3 or BC7 DDS -> (width, height, RGBA bytes).

    BC1 blocks are 8 bytes (colour only, optional 1-bit alpha); BC3 blocks are
    16: an 8-byte alpha block (two endpoints plus 3-bit indices, packed LSB
    first across 6 bytes) followed by a BC1 colour block in its opaque mode.
    """
    width, height, codec, data = mip0(dds)
    if codec == "bc7":
        try:
            import texture2ddecoder
        except ImportError as e:
            raise RuntimeError(
                "BC7 DDS needs texture2ddecoder; install it with "
                "'python -m pip install texture2ddecoder'") from e
        # decode_bc7 is a native extension: it trusts width/height and walks
        # the buffer, so `data` MUST be the exact mip 0 that mip0() bounds.
        # Handing it dds[offset:] read past the end. See mip0's docstring.
        bgra = texture2ddecoder.decode_bc7(data, width, height)
        rgba = bytearray(bgra)
        for i in range(0, len(rgba), 4):
            rgba[i], rgba[i + 2] = rgba[i + 2], rgba[i]
        return width, height, bytes(rgba)
    bc3 = codec == "bc3"
    step = 16 if bc3 else 8
    out = bytearray(width * height * 4)
    bw, bh = (width + 3) // 4, (height + 3) // 4
    p = 0
    for by in range(bh):
        for bx in range(bw):
            if bc3:
                a0, a1 = data[p], data[p + 1]
                abits = int.from_bytes(data[p + 2:p + 8], "little")
                alpha = [a0, a1]
                if a0 > a1:
                    alpha += [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
                else:
                    alpha += [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)]
                    alpha += [0, 255]
                c0, c1, bits = struct.unpack_from("<HHI", data, p + 8)
            else:
                abits, alpha = None, None
                c0, c1, bits = struct.unpack_from("<HHI", data, p)
            p += step
            cols = _bc1_colours(c0, c1, opaque=bc3)
            for py in range(4):
                y = by * 4 + py
                if y >= height:
                    continue
                row = (bits >> (py * 8)) & 0xFF
                for px in range(4):
                    x = bx * 4 + px
                    if x >= width:
                        continue
                    r, g, b, a = cols[(row >> (px * 2)) & 3]
                    if alpha is not None:
                        a = alpha[(abits >> (3 * (py * 4 + px))) & 7]
                    o = (y * width + x) * 4
                    out[o:o + 4] = bytes((r, g, b, a))
    return width, height, bytes(out)


def encode_png(width, height, pixels, alpha=False):
    """Minimal RGB8 / RGBA8 PNG (filter type 0 per scanline)."""
    n = 4 if alpha else 3
    raw = bytearray()
    stride = width * n
    for y in range(height):
        raw.append(0)
        raw += pixels[y * stride:(y + 1) * stride]

    def chunk(tag, payload):
        return (struct.pack(">I", len(payload)) + tag + payload
                + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF))

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6 if alpha else 2, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
            + chunk(b"IEND", b""))


def multiply_to_alpha(rgba):
    """Re-encode a MULTIPLY decal as a normal alpha-blended one.

    NieR's CNS00 shader multiplies its texture over what is already drawn:
    white leaves the surface alone, dark tints it. glTF has no multiply mode,
    and three.js's MultiplyBlending does not reproduce it here -- fed straight
    through, A2's eyeshadow decal is an opaque white lens over each eyeball.

    The visual intent survives a change of encoding: alpha = 1 - luminance, so
    the white of the decal becomes fully transparent and its dark lash line
    stays. Not algebraically identical to a multiply over an arbitrary
    background, but identical where the decal is white (the bulk of it) and
    correct in kind where it is dark.
    """
    out = bytearray(rgba)
    for i in range(0, len(out), 4):
        lum = (out[i] * 299 + out[i + 1] * 587 + out[i + 2] * 114) // 1000
        out[i + 3] = 255 - lum
    return bytes(out)


def pack_orm(rgba):
    """NieR's g_MaskMap -> a glTF occlusion/roughness/metalness texture.

    The packing was read off the game rather than assumed, by comparing the
    per-channel means of every material's mask across four characters:

        R  METALNESS   2B's armour plate 212, her bodysuit 4, skin 0.4 on every
                       character, eyes 0.4. Visually a few flat blocks.
        G  ROUGHNESS   continuous, panel by panel; satin 31, armour 117.
        B  AMBIENT OCC near-white with the panel seams darkened; 132..255.

    glTF wants occlusion in R, roughness in G and metalness in B, so R and B
    swap.

    METALNESS WAS BRIEFLY DROPPED AND THAT WAS A MISTAKE, worth recording. Fed
    through at ~0.83 the armour renders BLACK, and I judged that wrong against
    an assumption that 2B's armour is light plate. A screenshot of the armour
    IN GAME settles it: it is black, glossy, with brass ribbing and cyan
    accents. The dark render was the right one and the assumption was the bad
    input. R is metalness and it is used.

    Hair01's mask is GREYSCALE on every model (R == G == B), which cannot be
    this packing and means something else in that shader -- build_a2.py does not
    use it there.
    """
    out = bytearray(rgba)
    for i in range(0, len(out), 4):
        r, b = out[i], out[i + 2]
        out[i], out[i + 2] = b, r      # R <- occlusion, B <- metalness
    return out


def to_png(dds, keep_alpha=True, multiply=False, orm=False):
    """Any supported DDS -> PNG bytes. Drops the alpha channel if it is
    effectively opaque, which keeps the common case a third smaller.

    BC7 endpoint quantization can decode an authored opaque channel as 254
    rather than 255. Treating that one-level error as transparency makes the
    exporter mark whole clothing materials BLEND, producing camera-dependent
    depth sorting. Real cutouts have alpha below this near-opaque band.
    """
    w, h, rgba = decode(dds)
    if multiply:
        return encode_png(w, h, multiply_to_alpha(rgba), alpha=True)
    if orm:
        rgba = pack_orm(rgba)
        rgb = bytearray()
        for i in range(0, len(rgba), 4):
            rgb += rgba[i:i + 3]
        return encode_png(w, h, bytes(rgb))
    if keep_alpha and any(rgba[i] < 254 for i in range(3, len(rgba), 4)):
        return encode_png(w, h, rgba, alpha=True)
    rgb = bytearray()
    for i in range(0, len(rgba), 4):
        rgb += rgba[i:i + 3]
    return encode_png(w, h, bytes(rgb))


def albedo_png(wta, wtp, index=0):
    dds = split_wtp(wta, wtp)[index]
    w, h, rgb = decode_dxt1(dds)
    return encode_png(w, h, rgb)
