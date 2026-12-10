"""Make .rooms files for the OpenAL Soft backend from the stock EAGLE room files (eagle/*.eal).

For every eagle/<map>.eal in the game's pk3s that has a matching maps/<map>.bsp, read the world bounds from the
BSP and run the 32-bit tools/sound/eal_extract (which needs Creative's EaxMan.dll, kept in codemp/) to write
sound/rooms/<map>.rooms. The output is derived from the player's own game files and is not committed.

    python tools/sound/make_rooms.py --base <GameData/base> --extract <eal_extract.exe> --eaxman <EaxMan.dll>
        --out <folder> [--cell 32] [--only mp/ffa3]
"""
import argparse
import os
import struct
import subprocess
import sys
import tempfile
import zipfile


def pk3s(base):
    names = sorted(n for n in os.listdir(base) if n.lower().endswith('.pk3'))
    return [os.path.join(base, n) for n in names]


def collect(base):
    """Latest copy of each eagle/*.eal and maps/*.bsp across the pk3s (later packs win, as in the game)."""
    eal, bsp = {}, {}
    for pk in pk3s(base):
        try:
            z = zipfile.ZipFile(pk)
        except zipfile.BadZipFile:
            continue
        for n in z.namelist():
            low = n.lower().replace('\\', '/')
            if low.startswith('eagle/') and low.endswith('.eal'):
                eal[low[len('eagle/'):-4]] = (pk, n)
            elif low.startswith('maps/') and low.endswith('.bsp'):
                bsp[low[len('maps/'):-4]] = (pk, n)
    return eal, bsp


def world_bounds(data):
    """mins, maxs of the world model (model 0) of an RBSP/IBSP file."""
    ident, version = data[:4], struct.unpack_from('<i', data, 4)[0]
    if ident not in (b'RBSP', b'IBSP'):
        raise ValueError('not a BSP: %r' % ident)
    off, length = struct.unpack_from('<ii', data, 8 + 7 * 8)  # lump 7: models
    if length < 24:
        raise ValueError('no models lump')
    v = struct.unpack_from('<6f', data, off)
    return v[:3], v[3:]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--base', required=True)
    ap.add_argument('--extract', required=True)
    ap.add_argument('--eaxman', required=True)
    ap.add_argument('--out', required=True, help='folder that receives sound/rooms/<map>.rooms')
    ap.add_argument('--cell', type=float, default=32.0)
    ap.add_argument('--only', action='append', default=[])
    a = ap.parse_args()

    eal, bsp = collect(a.base)
    names = sorted(set(eal) & set(bsp))
    if a.only:
        names = [n for n in names if n in a.only]
    print('%d maps with both a room file and a BSP' % len(names))
    failed = 0
    with tempfile.TemporaryDirectory() as tmp:
        for name in names:
            pk, member = eal[name]
            ealpath = os.path.join(tmp, name.replace('/', '_') + '.eal')
            with zipfile.ZipFile(pk) as z, open(ealpath, 'wb') as f:
                f.write(z.read(member))
            bpk, bmember = bsp[name]
            with zipfile.ZipFile(bpk) as z:
                mins, maxs = world_bounds(z.read(bmember))
            dest = os.path.join(a.out, 'sound', 'rooms', name + '.rooms')
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            cmd = [a.extract, a.eaxman, ealpath, dest, str(a.cell)] + ['%g' % x for x in mins] + ['%g' % x for x in maxs]
            r = subprocess.run(cmd, capture_output=True, text=True)
            sys.stdout.write(r.stdout)
            if r.returncode != 0:
                failed += 1
                sys.stdout.write('FAILED %s: %s\n' % (name, r.stderr.strip()))
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
