"""Minimal CRI CPK reader - enough to locate and extract single files.

Format: "CPK " header wrapping an @UTF table; the CpkHeader row points at a TOC
table listing DirName/FileName/FileOffset/FileSize/ExtractSize per entry.

The library half of this file - everything above `if __name__ == "__main__"` -
takes a path in and gives bytes back. It knows nothing about any game, imports
nothing but `struct`, and is the root of the decode chain: no other module here
is needed to use it.
"""
import struct
import sys

# SET THIS if you want the demo block at the bottom to find your install. The
# reader itself never reads it; only `python cpk.py <pattern> [data dir]` does.
# The environment variable NIER_DATA overrides it for every module in this
# package.
import os

DEFAULT_DATA_DIR = os.environ.get(
    "NIER_DATA", "")

TYPES = {0: ("B", 1), 1: ("b", 1), 2: (">H", 2), 3: (">h", 2), 4: (">I", 4),
         5: (">i", 4), 6: (">Q", 8), 7: (">q", 8), 8: (">f", 4), 9: (">d", 8)}


def deobfuscate(buf):
    if buf[:4] == b"@UTF":
        return buf
    out = bytearray(buf)
    c, m = 0x5F, 0x15
    for i in range(len(out)):
        out[i] ^= c
        c = (c * m) & 0xFF
    return bytes(out)


def read_utf(buf):
    """-> (table_name, [row dicts])"""
    buf = deobfuscate(buf)
    assert buf[:4] == b"@UTF", "not a UTF table"
    base = 8
    rows_off, str_off, data_off = struct.unpack_from(">III", buf, base + 0)
    name_off, = struct.unpack_from(">I", buf, base + 0x0C)
    ncols, row_len = struct.unpack_from(">HH", buf, base + 0x10)
    nrows, = struct.unpack_from(">I", buf, base + 0x14)
    rows_off += base
    str_off += base
    data_off += base

    def gstr(o):
        e = buf.index(b"\0", str_off + o)
        return buf[str_off + o:e].decode("utf-8", "replace")

    p = base + 0x18
    cols = []
    for _ in range(ncols):
        flags = buf[p]
        p += 1
        noff, = struct.unpack_from(">I", buf, p)
        p += 4
        col = {"flags": flags, "name": gstr(noff), "const": None}
        storage = flags & 0xF0
        typ = flags & 0x0F
        if storage == 0x30:                      # constant, stored inline
            if typ == 0x0A:
                v, = struct.unpack_from(">I", buf, p)
                p += 4
                col["const"] = gstr(v)
            elif typ == 0x0B:
                o, s = struct.unpack_from(">II", buf, p)
                p += 8
                col["const"] = buf[data_off + o:data_off + o + s]
            else:
                f, sz = TYPES[typ]
                col["const"] = struct.unpack_from(f, buf, p)[0]
                p += sz
        cols.append(col)

    out = []
    for r in range(nrows):
        q = rows_off + r * row_len
        row = {}
        for col in cols:
            storage = col["flags"] & 0xF0
            typ = col["flags"] & 0x0F
            if storage == 0x10:
                row[col["name"]] = 0
                continue
            if storage == 0x30:
                row[col["name"]] = col["const"]
                continue
            if typ == 0x0A:
                v, = struct.unpack_from(">I", buf, q)
                q += 4
                row[col["name"]] = gstr(v)
            elif typ == 0x0B:
                o, s = struct.unpack_from(">II", buf, q)
                q += 8
                row[col["name"]] = buf[data_off + o:data_off + o + s]
            else:
                f, sz = TYPES[typ]
                row[col["name"]] = struct.unpack_from(f, buf, q)[0]
                q += sz
        out.append(row)
    return gstr(name_off), out


def _section(fh, off):
    fh.seek(off)
    magic = fh.read(4)
    fh.read(4)                       # unused / flag
    size, = struct.unpack("<Q", fh.read(8))
    return magic, fh.read(size)


def list_files(path):
    """-> list of {dir, name, offset, size, extract_size}"""
    with open(path, "rb") as fh:
        magic, blob = _section(fh, 0)
        if magic != b"CPK ":
            raise ValueError("not a CPK: %s" % path)
        _, rows = read_utf(blob)
        hdr = rows[0]
        toc_off = hdr.get("TocOffset") or 0
        content_off = hdr.get("ContentOffset") or 0
        if not toc_off:
            return []
        _, toc_blob = _section(fh, toc_off)
        _, entries = read_utf(toc_blob)
        base = min(toc_off, content_off) if content_off else toc_off
        out = []
        for e in entries:
            out.append({
                "dir": e.get("DirName", ""),
                "name": e.get("FileName", ""),
                "offset": base + e["FileOffset"],
                "size": e["FileSize"],
                "extract_size": e.get("ExtractSize", e["FileSize"]),
            })
        return out


def read_file(path, entry):
    with open(path, "rb") as fh:
        fh.seek(entry["offset"])
        data = fh.read(entry["size"])
    if data[:8] == b"CRILAYLA":
        data = crilayla(data, entry["extract_size"])
    return data


def crilayla(src, extract_size):
    """CRILAYLA: backwards LZ with a 0x100-byte uncompressed prefix."""
    usize, hsize = struct.unpack_from("<II", src, 8)
    out = bytearray(usize + 0x100)
    out[:0x100] = src[0x10 + hsize:0x10 + hsize + 0x100]
    src_end = 0x10 + hsize - 1
    bitpos = [0]

    def getbits(n):
        v = 0
        for _ in range(n):
            byte = src[src_end - (bitpos[0] >> 3)]
            bit = (byte >> (7 - (bitpos[0] & 7))) & 1
            v = (v << 1) | bit
            bitpos[0] += 1
        return v

    VLE = (2, 3, 5, 8)
    wp = usize + 0x100
    while wp > 0x100:
        if getbits(1):
            off = getbits(13) + 3
            length = 3
            for i, nb in enumerate(VLE):
                d = getbits(nb)
                length += d
                if d != (1 << nb) - 1:
                    break
                if i == len(VLE) - 1:
                    while True:
                        d = getbits(8)
                        length += d
                        if d != 255:
                            break
            for _ in range(length):
                out[wp - 1] = out[wp - 1 + off]
                wp -= 1
        else:
            out[wp - 1] = getbits(8)
            wp -= 1
    return bytes(out)


if __name__ == "__main__":
    import glob
    pat = sys.argv[1] if len(sys.argv) > 1 else "pl0000"
    root = sys.argv[2] if len(sys.argv) > 2 else DEFAULT_DATA_DIR
    for cpk in sorted(glob.glob(os.path.join(root, "*.cpk"))):
        try:
            files = list_files(cpk)
        except Exception as e:
            print("  !! %s: %s" % (os.path.basename(cpk), e))
            continue
        hits = [f for f in files if pat in f["name"]]
        print("%-14s entries=%-6d hits=%d %s"
              % (os.path.basename(cpk), len(files), len(hits),
                 [h["name"] for h in hits[:6]]))
