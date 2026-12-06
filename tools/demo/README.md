# dmpack: lossless compression for Jedi Academy demos

`dmpack` packs `.dm_26` demo files into `.dmz` archives about 12% of their original size, or
about a quarter of what `xz -9e` manages. Unpacking gives back the original **byte for byte**,
so the result plays in any client. A `.dmz` stores the original's size and SHA-256, and
nothing is written unless both match.

## Build

```
cd tools/demo/dmpack-rs
cargo build --release          # target/release/dmpack(.exe)
```

The one dependency, `liblzma-sys`, builds a static copy of xz 5.8.4. No other installs.

## Use

```
dmpack pack   [--v1|--v2|--exhaustive] [--fast] in.dm_26 out.dmz
dmpack unpack in.dmz out.dm_26
dmpack pack-dir   [--v1|--v2|--exhaustive] [--fast] [--overwrite|--skip-existing] [--jobs N] IN OUT
dmpack unpack-dir [--overwrite|--skip-existing] [--jobs N] IN OUT
dmpack verify [--jobs N] file.dmz|folder ...
dmpack test   [--v1|--v2|--exhaustive] [--fast] [--xz] demo.dm_26 ...
```

- **pack:** tries the v2 coder, and also the v1 stream format on files where it can win.
  Both are verified by decoding. The smaller is kept; raw LZMA is the last resort.
  - `--exhaustive` always builds both formats.
  - `--fast` trades a fraction of a percent of size for speed.
- **pack-dir / unpack-dir:**
  - mirror a folder tree, several files at a time;
  - refuse a run where two inputs would write the same output;
  - never replace an existing output unless `--overwrite` is given. `--skip-existing`
    resumes an interrupted run.
- **verify:** decodes and checks the hash without writing anything. It accepts folders.
- **test:** packs and unpacks in memory and prints a size table (`--xz` adds the xz -9e
  size).
- **Exit status:** 0 is success, 2 is a refused or failed file.

## For archives

- Verify every archive after packing (`dmpack verify --jobs 4 OUT`) before relying on it.
- One flipped bit makes a whole `.dmz` unreadable. Keep parity data (for example `par2`) or a
  second copy.
- The format is defined by the source. Keep this folder's source, including `Cargo.lock`,
  with the archives.

## Files

| Path | What it is |
|---|---|
| `dmpack-rs/` | The program, the reference implementation. It writes v2 model 5 and reads every earlier model. |
| `FORMAT.md` | The container and format, as a map for reading the code. |
| `dmpack.c`, `dmz2.h` | The earlier C version, frozen at v2 model 3. Rust writes model 3 byte-identically when asked (`DMPACK_WRITE_MODEL=3 dmpack pack --v2`). |
| `dmpack.py` | A Python reference for the v1 format. It writes files byte-identical to `dmpack pack --v1` and reads them. |
| `gen_dm26_tables.py` | Generates the field tables and Huffman code from the engine sources (`dm26_tables.rs`, `.h`, `.py`). |
