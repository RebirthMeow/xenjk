"""Rewrite a pk3 so its large deflated entries inflate on several threads in xenjk, and stay ordinary zip/deflate.

Each large entry is deflated again in independent parts: every part (--part-mb of uncompressed data, the last one
shorter) gets its own compressor and ends with a full flush, so the parts together are one valid deflate stream
that any unzip reads, while each part can also be inflated alone from its own start. The entry's central-directory
extra field 0x6A78 ("xj") lists where each part starts (files.cpp, FS_PARTS_ID):
    u8 version (1), u32 partSize, u32 count, count x u64 packed offset (the first is 0), little-endian
Other readers skip an extra field they do not know. Every other entry is copied byte for byte (its packed data).

usage: python -I tools/pk3_parts.py <in.pk3> <out.pk3> [--min-mb 32] [--part-mb 8] [--level 9] [--threads 8]
Checks the result: every entry's CRC-32 and size, read back through Python's zipfile.
"""
import argparse, concurrent.futures, os, struct, sys, zipfile, zlib

PARTS_ID = 0x6A78


def local_data_start(f, info):
    f.seek(info.header_offset)
    h = f.read(30)
    if h[:4] != b"PK\x03\x04":
        raise SystemExit("bad local header: %s" % info.filename)
    n, e = struct.unpack("<HH", h[26:30])
    return info.header_offset + 30 + n + e


def deflate_part(data, level, last):
    c = zlib.compressobj(level, zlib.DEFLATED, -15, 9)
    return c.compress(data) + c.flush(zlib.Z_FINISH if last else zlib.Z_FULL_FLUSH)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("src"); ap.add_argument("dst")
    ap.add_argument("--min-mb", type=float, default=32)
    ap.add_argument("--part-mb", type=float, default=8)
    ap.add_argument("--level", type=int, default=9)
    ap.add_argument("--threads", type=int, default=8)
    a = ap.parse_args()
    part = int(a.part_mb * (1 << 20))
    zin = zipfile.ZipFile(a.src)
    raw = open(a.src, "rb")
    out = open(a.dst + ".tmp", "wb")
    central = []
    pool = concurrent.futures.ThreadPoolExecutor(a.threads)
    for info in zin.infolist():
        name = info.filename.encode("utf-8" if info.flag_bits & 0x800 else "cp437")
        offset = out.tell()
        if offset > 0xFFFFFFFF:
            raise SystemExit("the output passes 4 GB (zip64 is not written by this tool)")
        extra_c = b""
        if info.compress_type == zipfile.ZIP_DEFLATED and info.file_size >= a.min_mb * (1 << 20) and info.file_size <= 0xFFFFFFFF:
            # read whole parts in order, compress them on the pool
            src = zin.open(info)
            futures, crc, size = [], 0, 0
            while True:
                d = src.read(part)
                if not d:
                    break
                crc = zlib.crc32(d, crc)
                size += len(d)
                futures.append((d, None))
            n = len(futures)
            jobs = [pool.submit(deflate_part, d, a.level, i == n - 1) for i, (d, _) in enumerate(futures)]
            packed_parts = [j.result() for j in jobs]
            futures = None
            offs, pos = [], 0
            for p in packed_parts:
                offs.append(pos); pos += len(p)
            if size != info.file_size or crc != info.CRC:
                raise SystemExit("read back mismatch: %s" % info.filename)
            payload = struct.pack("<BII", 1, part, n) + b"".join(struct.pack("<Q", o) for o in offs)
            if len(payload) > 0xFFFF:
                raise SystemExit("too many parts for one extra field: %s" % info.filename)
            extra_c = struct.pack("<HH", PARTS_ID, len(payload)) + payload
            csize, method = pos, 8
            print("%s: %d parts, %.1f -> %.1f MB (was %.1f MB)" % (info.filename, n, size / 1e6, csize / 1e6, info.compress_size / 1e6), flush=True)
            data_iter = packed_parts
        else:
            start = local_data_start(raw, info)
            raw.seek(start)
            csize, method, crc, size = info.compress_size, info.compress_type, info.CRC, info.file_size
            data_iter = None
        dostime = (info.date_time[3] << 11) | (info.date_time[4] << 5) | (info.date_time[5] // 2)
        dosdate = ((info.date_time[0] - 1980) << 9) | (info.date_time[1] << 5) | info.date_time[2]
        flags = info.flag_bits & ~0x8
        if csize > 0xFFFFFFFF or size > 0xFFFFFFFF:
            raise SystemExit("zip64 entry not supported: %s" % info.filename)
        out.write(struct.pack("<4sHHHHHIIIHH", b"PK\x03\x04", 20, flags, method, dostime, dosdate, crc, csize, size, len(name), 0))
        out.write(name)
        if data_iter is not None:
            for p in data_iter:
                out.write(p)
        else:
            left = csize
            while left:
                d = raw.read(min(left, 64 << 20))
                if not d:
                    raise SystemExit("short read: %s" % info.filename)
                out.write(d); left -= len(d)
        central.append(struct.pack("<4sHHHHHHIIIHHHHHII", b"PK\x01\x02", info.create_version | (info.create_system << 8), 20,
                                   flags, method, dostime, dosdate, crc, csize, size, len(name), len(extra_c), 0, 0,
                                   info.internal_attr, info.external_attr, offset) + name + extra_c)
    cd_start = out.tell()
    for c in central:
        out.write(c)
    cd_size = out.tell() - cd_start
    if cd_start > 0xFFFFFFFF or len(central) > 0xFFFF:
        raise SystemExit("zip64 needed (not written by this tool)")
    out.write(struct.pack("<4sHHHHIIH", b"PK\x05\x06", 0, 0, len(central), len(central), cd_size, cd_start, 0))
    out.close()
    # check: every entry reads back with its CRC through an ordinary unzip
    z = zipfile.ZipFile(a.dst + ".tmp")
    bad = z.testzip()
    if bad:
        raise SystemExit("check failed: %s" % bad)
    z.close()
    os.replace(a.dst + ".tmp", a.dst)
    print("%s: %.1f MB (was %.1f MB)" % (a.dst, os.path.getsize(a.dst) / 1e6, os.path.getsize(a.src) / 1e6))


if __name__ == "__main__":
    main()
