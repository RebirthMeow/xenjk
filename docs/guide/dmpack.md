# dmpack: lossless demo compression

`dmpack` packs Jedi Academy multiplayer demos (`.dm_26`) into `.dmz` archives about 12% of their original size, or
about a quarter of what `xz -9e` manages. Unpacking gives back the original **byte for byte**, so the result plays in
any client. It is a standalone command-line tool in `tools/demo/`: it needs no engine, game files or other part of
xenjk.

## What it does

A demo is a recording of the server-to-client messages, and most of what they carry is predictable: positions follow
velocities, fields repeat from the last snapshot, angles move in small steps. `dmpack` parses every message the way
the client does and codes each value against a prediction from the values before it, with a context-mixing
arithmetic coder. Text, raw payloads and anything it cannot model go to LZMA.

**Why it is lossless whatever the demo holds.** The packer records every `MSG_ReadBits` call as `(width, value)`.
Writing those values back through the same raw-bit and Huffman rules reproduces the message exactly, whatever the
values mean. A parser that misreads a mod's data costs ratio, not correctness. A message the parser cannot finish
(overrun, unknown command, Huffman escape) is stored raw, and bits left after the parse ends are stored verbatim.

Every pack is checked by decoding before anything is written. A `.dmz` stores the original's size and SHA-256, and
unpacking writes nothing unless both match.

## Take this piece

| Path | What it is |
|---|---|
| `tools/demo/dmpack-rs/` | The program and the reference implementation (Rust). It writes v2 model 5 and reads every earlier model. `main.rs`: CLI and container; `common.rs`: SHA-256, LZMA, bits; `v1.rs`, `v2.rs`: the two coders; `dm26_tables.rs`: the generated field tables. |
| `tools/demo/dmpack.c`, `dmz2.h` | The earlier C version, frozen at v2 model 3. |
| `tools/demo/dmpack.py` | A Python reference for the v1 format. It writes files byte-identical to `dmpack pack --v1` and reads them. |
| `tools/demo/gen_dm26_tables.py` | Generates the field tables and Huffman code from the engine sources (`dm26_tables.rs`, `.h`, `.py`). |

The tool reads the engine's message format, not its code, so it works on demos from any client that writes
`.dm_26`, stock or modded.

## Do it yourself

### Build

```
cd tools/demo/dmpack-rs
cargo build --release          # target/release/dmpack(.exe)
```

The one dependency, `liblzma-sys`, builds a static copy of xz 5.8.4. Nothing else needs installing.

### Use

```
dmpack pack   [--v1|--v2|--exhaustive] [--fast] in.dm_26 out.dmz
dmpack unpack in.dmz out.dm_26
dmpack pack-dir   [--v1|--v2|--exhaustive] [--fast] [--overwrite|--skip-existing] [--jobs N] IN OUT
dmpack unpack-dir [--overwrite|--skip-existing] [--jobs N] IN OUT
dmpack verify [--jobs N] file.dmz|folder ...
dmpack test   [--v1|--v2|--exhaustive] [--fast] [--xz] demo.dm_26 ...
```

- **pack** tries the v2 coder, and also the v1 format on files where it can win. Both are verified by decoding and
  the smaller is kept; raw LZMA is the last resort. `--exhaustive` always builds both formats; `--fast` trades a
  fraction of a percent of size for speed.
- **pack-dir / unpack-dir** mirror a folder tree, several files at a time. They refuse a run where two inputs would
  write the same output, and never replace an existing output unless `--overwrite` is given. `--skip-existing`
  resumes an interrupted run.
- **verify** decodes and checks the hash without writing anything. It accepts folders.
- **test** packs and unpacks in memory and prints a size table (`--xz` adds the `xz -9e` size).
- **Exit status:** 0 is success, 2 is a refused or failed file.

### For archives

- Verify every archive after packing (`dmpack verify --jobs 4 OUT`) before relying on it.
- One flipped bit makes a whole `.dmz` unreadable. Keep parity data (for example `par2`) or a second copy.
- The format is defined by the source. Keep `tools/demo/`, including `Cargo.lock`, with the archives.

## The format

The Rust crate is normative; this section is a map for reading it. The C version writes and reads the same format
up to v2 model 3, byte for byte, with one exception: on a demo containing a `-0.0` grid angle the C encoder fails
its own v2 check and writes v1, while Rust writes v2. Both read each other's files. All integers are little-endian.

### The input: dm_26 demo files

A demo is a sequence of records `{ i32 sequence, i32 length, length bytes }`, then a trailer. A file usually ends
with `{ -1, -1 }`, but any bytes after the last whole record count as the trailer. Each payload is one
server-to-client message, as `MSG_WriteBits` produced it: for each value of n bits, the low `n & 7` bits are written
raw, and each remaining whole byte goes through a fixed Huffman code (`codemp/qcommon/huffman.cpp`, `msg.cpp`).

A message is parsed the way the client does it (`codemp/client/cl_parse.cpp`): server commands, gamestate,
snapshots. Snapshots hold delta-compressed playerstates and entity states, using the field tables in `msg.cpp` (the
`_OPTIMIZED_VEHICLE_NETWORKING` variant). `python tools/demo/gen_dm26_tables.py` generates the tables and the
Huffman code from those engine files; the generated output is checked in.

### Common header

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `DMZ1` (the same for all modes) |
| 4 | 1 | mode: 0 = v1 streams, 1 = raw LZMA, 2 = v2 |
| 5 | 8 | original size |
| 13 | 32 | SHA-256 of the original |

**Model fingerprint.** The first 8 bytes of `sha256("dmz-model-<V>:" + TABLES_SHA)`, where `V` is 1 for mode 0 and 5
for mode 2 as written now (models 3 and 4 are still read), and `TABLES_SHA` hashes the generated field tables. A
file with an unknown fingerprint is refused with a clear error rather than garbage.

**Size.** A header claiming an original over 16 GiB (2^34 bytes) is refused at once, and packing refuses inputs over
16 GiB.

**LZMA** below means a raw LZMA2 stream with no xz container. Packing uses preset 9e (9 with `--fast`), with the
smallest power-of-two dictionary that covers the input, capped at 64 MB; unpacking always uses 64 MB. Every LZMA
stream must be complete (end marker present) and exactly the rest of its input: a cut stream, or any byte after the
end marker, is refused.

### Mode 1: raw

The header, then LZMA of the whole original file (lc 3, pb 2). This is the last-resort fallback.

### Mode 0: v1 streams

Layout: the header; the 8-byte fingerprint; `u32 toc_compressed_len`; `u32 stream_count`; LZMA(toc) with lc 3,
pb 2; LZMA(body) with lc 0, pb 0.

- **TOC.** One entry per stream, sorted by name: `u8 name_len, name, u32 length`. The body is all the streams
  concatenated in TOC order.
- **Streams.** Each context gets its own stream: a field, a flag, a string and so on. Contexts are named like `e.F6`
  (entity float field 6), `p.c12.0` (playerstate change flag 12 when it was 0 last time) or `M.seq`.
- **Byte planes.** A value of n bits is stored as ceil(n/8) bytes: byte b goes to stream `name#b`, and plane 0 has
  no suffix.
- **Prediction.** Many values are stored as a zigzag-coded difference from a prediction: the last value in the same
  slot; server time; for full floats, their order-preserving integer, offset by `base + velocity * dt`.

After the end message every stream must be used up exactly (the trailer stream is the rest), and a TOC name may not
contain a NUL byte.

The v1 packer stores a message raw when a float prediction's arithmetic gives NaN (NaN bits differ between CPUs),
when an area mask is over 32 bytes, or when a configstring index is 1700 or more (the engine refuses both). The
decoder still follows the old arithmetic, so files written before these rules decode as before. `dmpack.py`
implements mode 0 with the same rules.

### Mode 2: v2

Layout:
1. the header;
2. the 8-byte fingerprint (model 5; models 3 and 4 for older files);
3. `u8 key_count`, then `key_count` 32-byte keys (see "Encrypted spec info");
4. `u32 ac_len`, then the arithmetic-coded stream;
5. LZMA of the byte stream: text bytes, raw message payloads and the trailer, in the order the decoder consumes
   them. Model 5 writes lc 2, pb 0; models 3 and 4 wrote lc 3, pb 2. LZMA2 carries these settings in the stream,
   so the decoder is the same.

The decoder ends with every coder byte read and none past the end: it reads 4 bytes ahead and the encoder flushes 4,
so this holds exactly for every valid file.

**Message loop.** For each message `M.kind` comes first: 0 = parsed, 1 = raw, 2 = end. Then `M.seq`, predicted as
the previous sequence + 1; for raw messages `M.rawlen`, with the payload in the byte stream; for parsed messages the
parse, then `M.tailn` and the tail bits.

**Value coding.** A carry-less 32-bit binary arithmetic coder, lpaq style. Each bit is mixed from three hashed
context models (a table of 2^24 entries) by a logistic mixer, with one integer weight set per (context, role). An
n-bit value is coded as an "equal to the last value in this (context, slot)" bit, then if not equal a 6-bit
bit-length tree, then the mantissa bits. Entity angles on the 1/65536-turn grid use a sign-and-magnitude path
instead.

**Two-phase decode per message.** Only flags and integers steer the parse, never a full-precision float. So the
decoder:
1. parses the message, decoding flags, integers, text, integral floats and grid angles inline and *deferring* full
   floats;
2. codes the deferred floats per entity group:
   - players first: other fields, then vz, then horizontal velocity (simplified pmove over the trajectory clock,
     five hypotheses, with the step chosen by history), then position;
   - then the playerstate: a spectator's origin is copied from the followed player;
   - then all other entities: copies of the playerstate or a player's position;
3. writes the message bits in parse order.

The encoder parses from the bits first, then replays exactly the decoder's order.

**Determinism.** Where a prediction's float arithmetic can produce NaN, model 5 replaces the result with the fixed
bits `0x7fc00000` (x86 and ARM produce different NaN bits for `inf - inf`); the other predictions already fall back
to stored bits on NaN. The model's state uses integers and IEEE doubles. Rust never fuses a multiply and an add
unless the code asks for it (it does not), the 32-bit build uses SSE2, not x87, and sin and cos are the program's
own polynomials. (The C version needed `-ffp-contract=off` for the same reason.) A file must decode identically
with any conforming compiler and CPU. **Treat this as a claim to test, not a fact.**

### Encrypted spec info (base_enhanced)

Servers running base_enhanced (a server mod, not part of this repository: `crypto.c`, `g_specbatch.c`,
`g_main.c`) send spec info as ChaCha20 ciphertext (the original 64-bit-nonce variant), packed 7 bits per
character (`Crypto_Pack7Bit`):

- `kls -1 -1 encs <proto> <seq> <team> <part> "<packed>"`: nonce = team, block counter = (seq\*4 + part)\*8,
  512 bytes (the format from base_enhanced commit 64bfc7b, `g_main.c`).
- `kls -1 -1 encb <proto> <seq> "<packed>"`: nonce = 0x5342, counter = seq\*13, variable length (`g_specbatch.c`).
  It is untested against real data: no demo here contains it.
- `kls -1 -1 enck <proto> "<64 hex>"`: the round's key, published at intermission.

A pre-pass collects every `enck` key into the header table. In the byte stream, the opening quote of an
`encs`/`encb` payload is followed by a flag byte: 0 means "stored as is"; k means key k, followed by `u16 L` and the
L plaintext bytes, and the payload characters are not stored. The packer only does this when repacking the
plaintext reproduces the payload exactly and a later `enck` exists; the key for a message is the first `enck` after
it. XOR is its own inverse, so the transform is exact for any key, nonce or counter.

### Models 4 and 5

The decoder takes its coding switches (`v2::Cfg`) from the fingerprint it reads, so older files decode exactly as
before.

Model 4 over model 3 adds two zero-width helper records (`K_PSBEGIN` snapshots the playerstate before its delta,
`K_IZERO` marks an eType sent as zero) and new contexts appended after every model 3 name, so model 3 context ids
are unchanged. It codes differently:
1. `origin` and `origin2` are predicted as copies of `pos.trBase` when they matched last frame.
2. Playerstate view angles use the angle-step coder.
3. The recorder's own playerstate gets the player physics model when not following anyone, using its own gravity,
   speed, groundEntityNum and movementDir, with commandTime as the clock.
4. Integer velocities (`K_TRUNC`, as snapped-vector servers send them) go through the physics prediction.
5. An eType sent as zero sets the model's eType to 0.

Model 5 (current) over model 4:
1. Fixed NaN bits: the playerstate-height and origin2-offset predictions use `0x7fc00000` when their f32 sum is NaN.
2. A parsed message is at most 49,152 bytes (the engine's `MAX_MSGLEN`) and at most 2 x 49,152 x 8 + 1,024
   records. The packer stores a longer message raw, and the key pre-scan follows the same rule.
3. The byte stream is written with LZMA lc 2, pb 0.

`DMPACK_WRITE_MODEL=4` writes model 4; `DMPACK_WRITE_MODEL=3 dmpack pack --v2` writes model 3, byte-identical to the
C version. Any other value is refused. An experiments build (`--features experiments`) with a non-default
`DMPACK_M4_MASK` writes the fingerprint `sha256("dmz-model-<V>-mask-<m>:" + TABLES_SHA)[:8]`, which normal builds
refuse.

### Choosing what to write

`pack`:
1. builds v2 and checks it by decoding and comparing with the original as it decodes;
2. also builds v1 (checked the same way) when that can win: always for inputs up to 2 MB; for larger inputs it packs
   three 1 MB windows of whole records with v1, at 0, 1/2 and 3/4 of the file, scales each to the file's size, and
   builds v1 when the smallest estimate is within 125% of the full v2 result;
3. keeps the smaller of the two;
4. stores raw if nothing structured round-trips, and checks that too. If even raw fails, the pack fails and nothing
   is written.

The fallback order is v2, then v1, then raw, whatever the flags. `--exhaustive` always builds both, `--v2` keeps v2
whenever it round-trips, and `--v1` never tries v2. Cargo features `force-v1` and `force-raw` force the fallback
paths in test builds.

## Limits and open issues

**Damaged files.** Output is never held whole; it is hashed as it is produced. `verify` discards it, the packer's
self-check compares it with the input as it comes, and `unpack` streams it to a temporary file that is renamed into
place only after the size and SHA-256 match. The v2 byte stream and raw mode are read on demand, so memory does not
grow with the size a header claims. What remains: time grows with the output, as for a genuine file of that size,
and memory is the v2 model (about 120 MB), the LZMA dictionary (64 MB), one message and, in v1, the decoded streams.

These are refused (exit 2):
- **Header size:** an original over 16 GiB.
- **Coder stream:** more than 8 bytes read past its end; at the end, any coder byte left unread.
- **Entity groups:** more than 16,384 in one message (a real message has about 1,026 at most). The packer stores
  such a message raw instead.
- **Model 5 messages:** a parsed message over 49,152 bytes or over its record limit.
- **Remaining output:** a tail or raw length that exceeds the output the header size still allows.
- **LZMA streams:** a cut stream, or bytes after the end marker.
- **v1 table of contents:** duplicate names, names with a NUL, trailing bytes, plane suffixes other than
  `#1`–`#3`; lengths summing to more than 8 x size + 64 MiB; a body that does not end exactly where the table says;
  streams not used up at the end; a message kind above 2.
- **Memory:** a failed allocation is a refusal, never an abort.

**Open.**
- Cross-CPU decoding is designed for (see Determinism) but not yet tested on a second architecture.
- The `encb` batch form of base_enhanced's spec info has not been seen in a real demo.
- The C and Python versions are frozen; only the Rust program gains new models.

## Further reading

The source in `tools/demo/dmpack-rs/src/`. `v2.rs` holds the model, and its comments name each context and
prediction.
