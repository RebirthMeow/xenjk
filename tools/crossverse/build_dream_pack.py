"""Pack the crossverse dream chain (maps/<map>.addents + the launch cfg) into zz_crossverse_dream.pk3.

python tools/crossverse/build_dream_pack.py [out.pk3]
The pack is inert without the crossverse-trailer game DLLs (stock ones never read .addents).
"""
import sys
import zipfile
from pathlib import Path

SRC = Path(__file__).resolve().parent / 'dream'


def main():
    out = Path(sys.argv[1] if len(sys.argv) > 1 else 'zz_crossverse_dream.pk3')
    files = sorted(p for p in SRC.rglob('*') if p.is_file())
    with zipfile.ZipFile(out, 'w', compression=zipfile.ZIP_DEFLATED) as zf:
        for p in files:
            zf.write(p, p.relative_to(SRC).as_posix())
    print(f'{out}: {len(files)} files')
    for p in files:
        print('  ' + p.relative_to(SRC).as_posix())


if __name__ == '__main__':
    main()
