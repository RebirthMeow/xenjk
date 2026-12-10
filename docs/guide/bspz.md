# BSPZ: map BSPs packed by prediction

## What it does

A BSPZ file stands in for a map's `.bsp`: same name, same place in the pack. The engine decodes it at load back to
the original file, byte for byte. So the map checksum, the Bot2 graph cache keyed on it, and every other reader of
the BSP see exactly what they saw before.

It was built for Beauclair (`w3_city`), whose 1.56 GB BSP is mostly cooked collision brushes:

| Form of w3_city.bsp | Size |
|---|---:|
| Deflate in the pk3 | 603 MB |
| zstd 19 `--long`, whole file | 518 MB |
| **BSPZ, 48 segments** | **173 MB** |

**Decode speed.** Decoding takes about 0.64 to 0.76 s on 16 threads, with the zstd and hash checks included, and
about 5 s on one thread.

**Load time.** The first load of the map file in a process took 0.9 s, against about 6 s for the deflated pack.
That 6 s is probably the cost of reading 603 MB from disk, but it was not proven. On a warm second load, BSPZ is about
0.45 s slower than deflate, because the decode costs more than the smaller read saves. The bigger win is the
download and disk size: the pack is less than a third of the size.

**How it codes.** Only the planes, brush sides and brushes lumps are coded. Every other lump is stored as one zstd
frame.

- **Bevel sides.** Two thirds of all sides are the compiler's box and edge bevels, and they are predicted from the
  brush's own corners.
- **Slab back faces.** These are predicted from their front faces.
- **Shared planes.** Planes that brushes share are named by distance.
- **Residuals.** What is left is coded in float steps.
- **Speed.** The brushes are cut into 48 segments that decode on separate threads.

The predictions use only `+ - * /` and `sqrt` in a fixed order. A fused multiply-add would round differently, so the
build turns contraction off for `cm_bspz.cpp`. Each 32 MB of the decoded file is checked against a stored XXH64
hash, and a decode that doesn't match is refused.

## Compatibility

**Only xenjk reads BSPZ.** A stock JKA, OpenJK or other engine sees a `.bsp` it cannot parse, and fails to load the
map. Ship a BSPZ pack only to players and servers running xenjk, or ship the plain BSP beside it for everyone else.
The repository's own Python readers of the BSP (`colbsp.read`) don't read BSPZ yet, so keep the plain BSP in your
build folder.

The decoder checks every index and length it reads, because maps arrive from servers. A damaged or truncated file is
refused with a clear `ERR_DROP` instead of being read out of bounds.

## Take this piece

| Piece | Files | Hooks |
|---|---|---|
| Codec | `codemp/qcommon/bspz_codec.h` | one routine codes both ways, shared by the engine and the encoder, so they cannot drift apart |
| Engine | `codemp/qcommon/cm_bspz.cpp/h`, `lib/zstd` (decoder only) | `CM_LoadMap_Actual`; `FS_ReadFile` decodes a BSPZ `.bsp` for a renderer that reads the file itself (after `vid_restart`) |
| Encoder | `tools/levelport/bspz/` (`bspz.cpp`, `pack.py`, `build.bat`) | offline |

## Do it yourself

```
tools\levelport\bspz\build.bat
tools\levelport\bspz\bspz.exe encode maps\<map>.bsp <work dir> 48
python -I tools\levelport\bspz\pack.py <work dir> <map>.bspz 19
tools\levelport\bspz\bspz.exe check <map>.bspz [out.bsp] [threads]
```

1. `build.bat` finds Visual Studio with vswhere and builds `bspz.exe`, along with zstd's decoder.
2. `encode` writes the coded streams. It takes about 45 s on w3_city.
3. `pack.py` packs the streams with zstd level 19, which takes about 2 minutes on w3_city.
4. `check` decodes the result and compares it against its hashes. Give it an output path to write the decoded BSP
   and compare it with your original.
5. Put the container in your pk3 as `maps/<map>.bsp`, **stored**, not deflated: it is already compressed.

BSPZ pays most on maps with many cooked collision brushes, like the level-port maps. A hand-built stock map is small
already.

## Limits and open issues

- The engine's decode (0.68 to 0.76 s) runs after the read. Decoding segments as their frames arrive would overlap
  the two.
- Face and wall normals (68 MB of the 173) are stored raw, so there is room to shrink it further.
- Cold loads from an empty file cache were not measured.

## Further reading

- [docs/levelport-bspz.md](../levelport-bspz.md): the full record, covering the coding of each side kind, the
  container layout, the load measurements, and what was tried and dropped.
