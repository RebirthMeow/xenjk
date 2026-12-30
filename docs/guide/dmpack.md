# dmpack: lossless demo compression

`dmpack` packs Jedi Academy multiplayer demos (`.dm_26`) into `.dmz` archives. A real collection of match demos comes
to about 18% of its original size, a quarter of what `xz -9e` manages (about 71%). The smaller test set below comes to
12%. Unpacking gives back the original **byte for byte**, so the result plays in any client. It is a standalone
command-line tool in `tools/demo/`: it needs no engine, game files or other part of xenjk.

This chapter is written for people who will never run dmpack. Most of it is a tour of a `.dm_26` file, part by part:
what the engine writes, how much of a demo each part is, how dmpack codes it, and what each idea gained or failed to
gain. Other Quake 3-derived games record demos the same way (the same message layer, with their own field tables),
so most of the ideas should carry over; dmpack itself has only been tested on Jedi Academy.

## What it does

A demo is a recording of the messages the server sent the client. Most of what they carry is predictable: positions
follow velocities, players move by the game's own physics, view angles come from 16-bit input, fields repeat from the
last snapshot, and reliable commands are resent until acknowledged. `dmpack` parses every message the way the client
does and codes each value against a prediction from what came before, with a context-mixing arithmetic coder. Text,
raw payloads and anything it cannot model go to LZMA.

**Why it is lossless whatever the demo holds.** The packer records every `MSG_ReadBits` call as `(width, value)`.
Writing those values back through the same raw-bit and Huffman rules reproduces the message exactly, whatever the
values mean. So the packer never has to understand a value to keep it: a parser that misreads a mod's data costs
ratio, not correctness. A message the parser cannot finish (overrun, unknown command, Huffman escape) is stored raw,
and bits left after the parse ends are stored verbatim. Across the 61 evaluation demos every message parsed; none
needed raw storage.

Every pack is checked by decoding before anything is written. A `.dmz` stores the original's size and SHA-256, and
unpacking writes nothing unless both match.

## Results

### A real collection

13,436 different demos, by size mostly full CTF matches, packed with the current version (model 5): 101.08 GB to
18.04 GB, or **17.8%**. This is the figure to expect for ordinary match demos.

| Demo size | Demos | Original | Packed to |
|---|---|---|---|
| over 20 MB | 383 | 12.76 GB | 11.4% |
| 10-20 MB | 5,042 | 67.85 GB | 18.5% |
| 3-10 MB | 2,644 | 18.81 GB | 19.8% |
| 1-3 MB | 405 | 0.86 GB | 16.8% |
| under 1 MB (short clips) | 4,962 | 0.80 GB | 23.1% |

Against ordinary compressors, on 40 demos of 3-40 MB picked at random from that collection (490,463,368 bytes):

| Compressor | Bytes | Of the original |
|---|---|---|
| `gzip -9` (what a zip file uses) | 384,624,647 | 78.4% |
| `bzip2 -9` | 380,882,172 | 77.7% |
| `zstd --ultra -22` | 352,218,575 | 71.8% |
| `7z -mx=9` | 349,046,699 | 71.2% |
| `xz -9e` | 348,794,276 | 71.1% |
| **dmpack** | **88,825,073** | **18.1%** |

On each of the 40, dmpack's file was 20-32% of the size of `xz`'s. General compressors do badly here because the
engine has already Huffman-coded every message.

### The test set

The versions of dmpack were compared on a smaller set, which packs better than a match collection. One unusual 36.8 MB
demo that repeats whole frames is 30% of it and packs to 7.5%; without that demo the set comes to about 14%.

Measured on 61 evaluation demos (122,457,458 bytes: CTF and siege matches recorded as player and as spectator, short
frag clips, and a few unusual demos):

| What | Bytes | Of the original | Of `xz -9e` |
|---|---|---|---|
| `xz -9e` | 63,339,928 | 51.7% | 100% |
| dmpack v1 (per-field streams + LZMA) | 1.4-2.9 times v2 on ordinary demos | | |
| dmpack v2, model 3 (the frozen C version's model) | 21,438,960 | 17.5% | 33.8% |
| dmpack v2, model 4 | 19,519,563 | 15.9% | 30.8% |
| **dmpack today (model 5, smaller of v1 and v2)** | **14,807,871** | **12.09%** | **23.4%** |

Some single demos (current version; the last three rows are model 4, within a few hundred bytes of it):

| Demo | Original | `xz -9e` | dmpack | Of the original | Of xz |
|---|---|---|---|---|---|
| 22.0 MB CTF demo, recorded as a spectator | 22,000,735 | 13,483,240 | 3,001,358 | 13.6% | 22.3% |
| 17.9 MB CTF demo, recorded while playing (base_enhanced server) | 17,875,975 | 11,996,412 | 2,379,339 | 13.3% | 19.8% |
| 14.7 MB siege demo (base_enhanced server) | 14,718,977 | 6,391,180 | 1,059,577 | 7.2% | 16.6% |
| 6.9 MB CTF demo from a server that rounds velocities | 6,948,511 | 5,302,268 | 1,521,741 | 21.9% | 28.7% |
| 92 KB frag clip | 91,984 | 65,896 | 19,738 | 21.5% | 30.0% |
| 53 short clips together | 14,701,415 | 9,165,888 | 2,924,254 | 19.9% | 31.9% |

Ordinary gameplay demos land at 7-26% of the original. A 20 MB demo packs in about 8-15 s and unpacks in 3-5.5 s,
with about 220 MB peak memory (x86-64). v1 decodes about seven times faster than v2 (42 MB/s
against 5.6 MB/s of output).

## Inside a .dm_26 file

### Where the bits go

Measured by running the v1 reference parser (`tools/demo/dmpack.py`) over eight demos and adding up the real wire
bits (after Huffman) each part of the message used. Percent of the whole file:

| Part | Spectator CTF | Playing CTF (BE) | Siege 3 MB | Frag clip | Siege 15 MB (BE) | Rounded-velocity CTF |
|---|---|---|---|---|---|---|
| Entity full floats (32-bit) | 41.3 | 25.2 | 36.3 | 24.1 | 11.2 | 26.0 |
| Entity integral floats + their int/full bit | 2.6 | 1.8 | 3.0 | 2.3 | 1.1 | 7.8 |
| Entity `pos.trTime` | 4.5 | 3.3 | 5.8 | 3.1 | 1.5 | 7.5 |
| Entity other ints | 2.8 | 2.1 | 3.0 | 3.2 | 1.4 | 4.1 |
| Entity change flags | 7.8 | 4.5 | 6.9 | 5.5 | 2.7 | 7.7 |
| Entity zero flags | 1.9 | 1.2 | 1.9 | 1.4 | 0.6 | 2.0 |
| Entity numbers, remove/no-delta bits, `lc` | 4.9 | 3.3 | 5.5 | 3.6 | 1.8 | 5.5 |
| Playerstate full floats | 1.0 | 5.5 | 8.5 | 10.8 | 4.0 | 9.0 |
| Playerstate other (flags, ints, arrays, `lc`) | 0.8 | 3.6 | 5.2 | 5.8 | 2.6 | 11.9 |
| Server commands: encrypted spec info | 0.0 | 36.6 | 0.0 | 0.0 | 60.6 | 0.0 |
| Server commands: other text | 28.8 | 8.4 | 14.1 | 21.4 | 8.1 | 5.9 |
| Server command sequence numbers | 0.3 | 0.4 | 0.6 | 0.6 | 0.7 | 0.4 |
| Gamestate (configstrings, baselines) | 0.0 | 0.1 | 0.4 | 10.5 | 0.1 | 0.2 |
| Snapshot header (time, delta, flags) | 0.7 | 1.1 | 2.0 | 1.7 | 1.0 | 3.5 |
| Area mask | 0.3 | 0.3 | 0.8 | 0.8 | 0.3 | 1.1 |
| Message: reliable ack + command bytes | 0.7 | 0.8 | 1.8 | 1.6 | 0.9 | 2.3 |
| Message padding after `svc_EOF` | 0.1 | 0.1 | 0.3 | 0.2 | 0.1 | 0.3 |
| File: 8-byte record headers + trailer | 1.3 | 1.6 | 3.7 | 3.2 | 1.4 | 4.9 |

(BE = recorded on a base_enhanced server.) What this says:

- **Entity floats are the main target.** Positions, velocities and angles sent as 32 raw bits are 24-41% of an
  ordinary demo. Everything clever in v2 is about predicting them.
- **Server-command text is the second.** 6-29% of the file, and on base_enhanced servers the encrypted spec info
  alone is 37-61% (and 29.5% of the 53-clip set). It needs a completely different tool (LZMA, and a key).
- **The playerstate matters for first-person demos.** It is 2% of a spectator demo, but 7-23% of the others.
- **Per-message overhead is 3-20%.** Record headers, the ack, command bytes, snapshot headers, area masks and padding
  add up; most when messages are small and frequent.

### File records

The client writes a demo in `cl_main.cpp`. `CL_Record_f` first writes a synthesized gamestate message (every
non-empty configstring in index order, then every entity baseline, then the client number and checksum feed). Then
`CL_WriteDemoMessage` writes each received message as `{ int32 serverMessageSequence, int32 length, payload }`. The
payload is the message after netchan decoding, starting at the reliable-ack long. `CL_StopRecord_f` appends
`{ -1, -1 }`. All integers are little-endian. Recording only starts after a non-delta snapshot arrives, so a demo
never deltas from a frame it does not contain.

**Learned:** the `{ -1, -1 }` end marker is not guaranteed. The spectator demo above has none. dmpack treats any
bytes after the last whole record as a trailer and stores them.

**dmpack:** the record sequence is predicted as the previous one + 1 (almost always exact), so record headers cost
nearly nothing. Each record is "parsed", "raw" or "end".

### The bit layer and Huffman

`MSG_WriteBits` in `msg.cpp` writes an n-bit value as its low `n & 7` bits raw, LSB first. Each remaining whole byte
then goes through a Huffman code. So 1-7-bit fields are raw, 8/16/32-bit fields are 1/2/4 Huffman symbols, and a
13-bit field is 5 raw bits + 1 symbol. The Huffman tree is effectively fixed. `MSG_initHuffman` feeds a static
frequency table (`msg_hData`, Quake 3's) into the adaptive Huffman once and never updates it. Codes run from 2 bits
(byte `0x00`) to 11 bits, so decoding is a 2048-entry lookup. `gen_dm26_tables.py` derives the 256 codes by compiling
the engine's own `huffman.cpp` against that table.

**Learned:**
- **Huffman makes floats bigger.** 32-bit float bytes are close to random, and the Q3 table favours small values:
  float fields take 4-5% more bits on the wire than their nominal width. Small ints shrink to about 0.8, text to
  0.92, the mostly-zero ack long to 0.43-0.49.
- **The real win is to remove the Huffman layer entirely.** dmpack never models Huffman codes. It decodes to values,
  codes the values, and re-applies the fixed code on unpack.
- **Every message ends with padding.** The writer rounds the message up to whole bytes, so 1-8 bits follow the last
  real bit (`8 - (bits mod 8)` in nearly every message; a few siege messages carry 9-81). The padding is **not always
  zero**: 40 of 364 messages in the frag clip and 1,853 of 14,924 in the 3 MB siege demo have set bits in it. It has
  to be stored, not assumed.

**dmpack:** everything after the parse ends is the message's "tail". It is coded as a bit count, then the bits.

**Open idea:** the tail length is almost always determined by where the parse ended, but dmpack codes it as a
generic 32-bit value. On a demo of many tiny messages that cost 4.2% of the coded stream. Predicting it from the
parse position (and the bits as zero) should remove nearly all of that. Not tried yet.

### Message header

`CL_ParseServerMessage` (`cl_parse.cpp`): the reliable-acknowledge long, then a loop of command bytes: `svc_nop`,
`svc_gamestate`, `svc_serverCommand`, `svc_download`, `svc_snapshot`, `svc_setgame`, `svc_mapchange`, until `svc_EOF`.
In ordinary demos every message but the gamestate holds exactly one snapshot, and about half also carry a server
command.

**dmpack:** the ack is predicted as its last value. Command bytes are coded under their own context, like any other
value.

### Gamestate: configstrings and baselines

`CL_ParseGamestate`: the server command sequence; then configstrings (`svc_configstring`: a 16-bit index and a big
string) and entity baselines (`svc_baseline`: a 10-bit number and a full delta from the null entity) until `svc_EOF`;
then the client number, checksum feed and a 16-bit leftover from the old random-map system. An index must be below
`MAX_CONFIGSTRINGS` (1700). Strings have two limits with an off-by-one between them: `MSG_ReadString` stops at 1023
characters, `MSG_ReadBigString` at 8191. A parser that wants to match the client must copy both.

Its size depends on demo length. In a long match it is a fraction of a percent; in a short frag clip it is 10.5% of
the file (configstrings 7.2%, baselines 3.2%).

**dmpack:** a configstring index is predicted as the previous index + 1, so the ascending run costs almost nothing.
The text goes to LZMA. Baselines are coded like any entity delta. The packer stores a message raw if an index is
1700 or more, since the engine would refuse it.

**Open idea:** the 53 clips share most of their gamestate text (same maps, same mods). Compressing their LZMA byte
streams together instead of one by one saved 12.5% of that part (121 KB, 4.1% of the clips' total). It is not used,
because each `.dmz` would then need the others, or a shared dictionary, to unpack.

### Server commands

`svc_serverCommand` is a sequence number and a string (`cs` configstring updates, chat, scores, mod commands). The
client ignores a command it has already seen, because **the server resends every reliable command until the client
acknowledges it**. So the same command, with the same sequence and text, appears in several consecutive messages.
Resends are 44-67% of all command text: 65.9% in the spectator demo, 44.1% in the 3 MB siege demo, 67.3% in the frag
clip.

**dmpack:** the sequence is predicted as its last value. The text bytes go, in decode order, to one LZMA stream per
file, which finds the resends and the repeated vocabulary at once. In model 5 that stream is written with LZMA
`lc 2, pb 0` instead of the default `lc 3, pb 2`. That is 0.31% smaller and costs the decoder nothing, because
LZMA2 carries its settings in the stream. A per-file search over every `(lc, pb)` pair was measured too (3,066 bytes over
56 files) and not adopted: a fixed setting needs no repeated trials.

On ordinary demos the LZMA block ends up 3-6% of the packed file. On short clips it is about a third, mostly
because of the next part.

### Encrypted spec info (base_enhanced)

base_enhanced, a server mod, sends spectators' and teammates' info as ChaCha20 ciphertext inside `kls` server
commands. It uses the original DJB ChaCha20 (64-bit nonce, 64-bit block counter), packed 7 bits per character
(`Crypto_Pack7Bit`: each character is `0x80 | 7 bits`) so it survives as a string:

- `kls -1 -1 encs <proto> <seq> <team> <part> "<packed>"`: nonce = team, block counter = (seq\*4 + part)\*8, 512
  bytes of plaintext.
- `kls -1 -1 encb <proto> <seq> "<packed>"`: nonce = 0x5342, counter = seq\*13, variable length. No real demo here
  contains one; it is tested only on made-up data.
- `kls -1 -1 enck <proto> "<64 hex>"`: the round's key, published at intermission.

Ciphertext does not compress, and on these servers it is 37-61% of a demo. **But the key is in the demo**, once the
round ends. dmpack collects every `enck` key in a first pass and stores them in the header. Then it stores each
payload as plaintext plus the number of the key that encrypts it (the first `enck` after it). The decoder encrypts
again and packs the 7-bit characters again. This only happens when unpacking and repacking reproduces the characters
exactly. XOR is its own inverse, so the round trip is exact for any key, nonce or counter, and a wrong guess only
costs ratio.

The plaintext compresses about 60 times (made-up `encb` data: 29.8 times). Without its key, the 17.9 MB playing demo
grows by 2.33 MB. That is less than the 5.6 MB of ciphertext text it carries, because about half the `encs` commands
are resends (see above), which LZMA catches even when encrypted.

**Learned:**
- **Short clips usually end before intermission, so they never get the key.** That unkeyed ciphertext (about 25 KB
  per clip) is why the LZMA block is a third of the clips' packed size. Nothing can be done about it without the key.
- **Unpacking the 7-bit characters to 8-bit bytes before LZMA does not help** (+642 bytes over 53 clips). LZMA
  already learns the constant top bit.
- **An unrecordable key still breaks nothing.** The header holds at most 64 distinct keys and 256 announcements.
  Past that limit, payloads may be matched to the wrong key, which still round-trips exactly (XOR) but costs ratio.

### Snapshot header and delta source

`SV_WriteSnapshotToClient` (`sv_snapshot.cpp`) / `CL_ParseSnapshot`: server time (long), `lastframe` (how many
messages back the delta source is; 0 = no delta), `snapFlags`, the area mask, the playerstate, an optional vehicle
playerstate, then the packet entities. The client keeps the last 32 snapshots (`PACKET_BACKUP`). The delta source is
valid only if it is still in that ring and its entities have not rolled out of the parse-entity buffer.

**dmpack:** the server time is coded as its difference from the last, so a steady snapshot interval becomes a
repeated value. The equal-to-last bit (see the coder below) codes that in a fraction of a bit.

**Learned:** dmpack has to replay the client's 32-slot snapshot ring and validity rule to parse at all. Whether a
vehicle playerstate follows depends on a field delta-coded from the source snapshot's playerstate. dmpack does not
copy the parse-entity age test, so in theory it could misjudge that on a strange demo. That would only cost ratio
(the message falls back to raw).

### Area mask

A byte count and that many bytes; the client refuses more than 32 (`MAX_MAP_AREA_BYTES`). About 0.3-1% of a demo.

**dmpack:** each byte is predicted from the same byte last snapshot. A message with a longer mask is stored raw.

### Playerstate

`MSG_WriteDeltaPlayerstate` (`msg.cpp`, built with `_OPTIMIZED_VEHICLE_NETWORKING`):

- A 1-bit "pilot" flag picks the table: `playerStateFields` (137 fields) normally, `pilotPlayerStateFields` (140)
  for a pilot riding inside a vehicle. A vehicle playerstate (`vehPlayerStateFields`, 69) follows when
  `m_iVehicleNum` is set.
- An `lc` byte: one more than the index of the last changed field. The table's first fields are the ones that change
  every frame (`commandTime`, origin, view angles, velocity...), so `lc` stays small when little else changes.
- One change bit per field below `lc`. A changed float that is a whole number in -4096..4095 goes as 13 bits
  ("integral float"); anything else as 32 raw bits. Changed ints go at their width. **Unlike entities, the
  playerstate has no zero flags.**
- The arrays (stats, persistant, ammo, powerups) each have a 16-bit change mask.
- Mods can change the field tables at run time (`ext_data/MP/netf_overrides.txt`, `psf_overrides.txt`, reloaded on
  `svc_setgame`). dmpack's tables are static, so such a demo misparses and falls back to raw: still exact, at about
  xz ratio.

**dmpack:**
- **Change bits** are coded with the field's own last change bit and history as context.
- **Ints** are predicted as their last value.
- **Full floats are deferred** to a second pass over the message (see "The coder"), so they can use everything else
  in the message.
- **A spectator's origin is a copy of the followed player's.** The followed player is found as the player entity
  whose position matched the playerstate's last frame. A spectator demo's playerstate costs almost nothing.
- **The recorder's own movement goes through the player physics** (below) when it is not following anyone. It uses
  the playerstate's own `gravity`, `speed`, `groundEntityNum` and `movementDir`, with `commandTime` as the clock.
  Before this (model 3), the recorder's own velocity and origin were 11.6% of the coded stream of the playing CTF
  demo and 20.8% of the 15 MB siege demo. Adding physics saved 224 KB over the 61 demos, 83 KB on the playing CTF
  demo alone. That is less than the 100-150 KB hoped for: the recorder runs the entity physics unchanged. A closer
  copy of pmove (friction, jumps, stairs) is the next step, not yet tried.
- **View angles use the angle-step coder** (below): -24.9 KB over the 61 demos.
- **Pilot and vehicle playerstates** use their own tables and contexts, with no special prediction. No real demo
  with vehicle riding was available; they are tested on made-up data only.

### Packet entities

`SV_EmitPacketEntities` walks the old and new entity lists, both sorted by number. Same number: delta from the old
state (nothing is written if unchanged). New number: delta from the baseline. Missing: a remove. The list ends with
number 1023 (`MAX_GENTITIES - 1`, 10 bits).

`MSG_WriteDeltaEntity`: number (10 bits), remove bit, has-delta bit, `lc` byte, then one change bit per field below
`lc`. There are 132 fields, ordered by how often they change: 0 `pos.trTime`, 1-2 `pos.trBase` x/y, 3 yaw, 4 z,
5 pitch, 6-7 velocity x/y, 8 `eType`, ... 22 `groundEntityNum`, 31 `speed`, 51 `angles2[1]` (a player's
`movementDir`).
- A changed **float** has a zero bit (0 = the value is 0.0), then the same 13-bit integral / 32-bit full choice as
  the playerstate.
- A changed **int** has a zero bit (0 = the value is 0), then the value.

**dmpack, the cheap parts (first pass):**
- **Entity number:** coded as the step from the previous number, with the previous number as context. The model
  learns "after entity 5 comes entity 9" for the regular set of moving entities.
- **Change bits:** the field's own last change bit for this entity, plus a short history.
- **`pos.trTime`:** predicted as its last value plus the server time elapsed since it was set. A moving player's
  `trTime` changes every snapshot by exactly that, so the residual is nearly always zero. (`trTime` alone is 3-7% of
  a demo on the wire.)
- **Ints:** last value per entity and field.
- **Integral floats:** the current value when it is a small integer.
- **Full floats:** if on the angle grid, coded at once (below); otherwise deferred to the second pass.

**Learned: the engine zeroes an int whose zero bit is 0, but predicting from that zero is worse.** dmpack keeps the
last non-zero value for prediction instead. Copying the engine exactly costs 3-8 KB per large demo. It was still
needed for one field: a stale `eType` let a slot that had stopped being a player keep using the player physics. Model
4 zeroes `eType` alone (+873 bytes over 61 demos, 0.004%), for correctness.

### Player physics

This is the main idea in v2. For player entities (and since model 4 the recorder's playerstate), the new velocity and
position are predicted by running a simplified copy of the game's own movement code:

- **Inputs:** the time step (from the two `pos.trTime` values, 1-200 ms), the old velocity, old and new yaw,
  `movementDir` (which of the 8 key directions is held), the player's `speed`, and whether it was and is on the
  ground (`groundEntityNum` is 1023 in the air).
- **Three regimes,** each with its own contexts and history: ground to ground, air to air, and the transitions.
- **Vertical velocity:** in the air, the old value minus gravity times dt; otherwise the old value plus the last
  acceleration. Gravity is learned from air frames (`-(Δvz)/dt`, accepted when it is a whole number between 100 and
  2000; it starts at 800). The playerstate path reads `ps.gravity` directly.
- **Horizontal velocity:** `ph_sim` runs pmove in substeps: ground friction (stopspeed 100, friction 6), then
  acceleration toward the wish direction (yaw interpolated across the step, plus `movementDir` × 45°). It accelerates
  at 10 on the ground and 1 in the air, capped so that velocity along the wish direction never passes `speed` (Q3's
  `PM_Accelerate`). Sine and cosine are dmpack's own polynomials (see Determinism).
- **Five hypotheses** of what the player did: keys held on the ground, keys held in the air, no keys (friction only),
  coasting (velocity unchanged), and plain extrapolation (`v + a·dt`).
- **Three substep sizes:** 3.5, 4.0 and 8.2 ms stand in for the unknown client frame time. Each candidate keeps a
  running average of its error (rate 0.05), and the best one is used. The hypothesis is the one that matched best last
  time in this regime.
- **Errors fall on a line.** Each hypothesis assumes its error lies along one direction. For the key hypotheses it is
  perpendicular to the wish direction; for friction, the old velocity's direction. (Why these directions were chosen
  is not recorded; the gain comes with the model 3 physics as a whole.) The component with more of that direction is
  coded first. The second is then predicted as the hypothesis plus the first's error carried along that line, so a
  single error is paid once instead of twice.
- **The air-strafe clamp.** Strafe-jumping holds velocity along the wish direction at exactly `speed`. If that held
  last frame, the second component is solved from `vx·cos + vy·sin = speed` once the first is known.
- **The coder is told how sure the prediction is.** Regime, hypothesis, and how far the chosen hypothesis is from the
  next best are all context, so the coder learns when to trust it.
- **Velocity before position.** Once the velocity is decoded, every (step, hypothesis) pair is scored against it. The
  best one predicts the position: `old + simulated displacement + (decoded v - simulated v) · dt/2`. Vertical
  position is unchanged on the ground and a trapezoid in the air. That best pair is also next frame's choice.
- **Rounded velocities.** Some servers send velocities as whole numbers, so they arrive on the 13-bit integral path
  instead of as floats. Model 4 sends those through the physics too, rounding the prediction. Before that, on the
  rounded-velocity CTF demo they were 13.9% of the coded stream (225 KB), predicted only by their last value. The
  change saved 60.9 KB over the 61 demos, almost all of it on that demo. With the playerstate physics it saves
  130.7 KB there.

**Gaps:** no record survives of how much each part of the model 3 physics gains alone, or why the step sizes are
3.5, 4.0 and 8.2 ms beyond "found while measuring".

### Angles: the 1/65536-turn grid

A player's view angles, and the yaw and pitch the server sends for player entities, are nearly always exact
multiples of 360/65536°, most likely because the client's commands carry angles as 16-bit values (`SHORT2ANGLE`).
They are sent as full 32-bit floats because they are rarely whole numbers.

**dmpack** tests *every* full float, not only angle fields: round `x·65536/360` to the nearest index and check that
turning the index back into a float gives exactly the same bits. If it does, one bit says "on the grid" and the
16-bit index step from the field's last index is coded. That replaces 32 bits of float with a small step, needs no
physics, and is done in the first pass.

Angle steps use their own coder: the magnitude's bit length (context: the last length and sign), then the sign
(context: the last sign), then the mantissa. In model 3, entity yaw and pitch were still 14% of the coded stream of
the spectator demo. Moving the playerstate's angles to the same coder (model 4) saved 24.9 KB.

**Learned, the -0.0 trap:** `-0.0` passes the grid test (index 0, and `-0.0` turned back is bit-identical). But the
decoder rebuilds `+0.0`. On the wire `0x80` is a 6-bit Huffman code and `0x00` a 2-bit one, so the message came out
4 bits short. The self-check caught it and the C version fell back to v1 for the whole file (+54% to +100% size).
dmpack now rebuilds the value from the index during the check and keeps `-0.0` off the grid path. Reading `msg.cpp`, the
engine should never send `-0.0` as a full float (its zero test treats `-0.0` as zero), so only damaged or crafted data
should have one.

### Copy predictors

Many floats are copies of another field or entity:

- **A spectator's origin** is the followed player's position (above).
- **An entity at the recorder's position:** a non-player entity whose x and y matched the playerstate origin last
  frame is predicted from it, with z = origin + view height.
- **An entity tied to a player** (`origin2` equal to some player's position): predicted from that player, with a
  learned height offset.
- **`origin` and `origin2` copying the entity's own `pos.trBase`** when they matched last frame (model 4). This saved
  1.59 MB over the 61 demos, almost all on one unusual demo where many entities carry the same coordinates in all
  three fields. On ordinary demos it saves a few KB each.

**Learned:** v2 has no general "this frame repeats an old one" model. One unusual 36.8 MB demo repeats whole frames;
there v1 (whose LZMA finds the repeats) is 2.6 times smaller than v2 even after the copy predictor (2.76 MB against
7.29 MB). This is why dmpack builds both formats (below).

### svc_download, svc_setgame, svc_mapchange, svc_nop

`svc_download` is not parsed; a message with one is stored raw (exact, at LZMA ratio). None appeared in any test
demo. `svc_setgame` (a game folder name, at most 64 bytes) is text. `svc_mapchange` and `svc_nop` carry nothing.

## The coder

### Two passes per message

Only flags and integers steer the parse, never a full-precision float. So the decoder works in two passes:

1. Walk the message in parse order, decoding flags, integers, text, integral floats and grid angles as they come, and
   *deferring* every other float.
2. Decode the deferred floats per entity: players first (other fields, then vertical velocity, horizontal velocity,
   then position, so position can use the decoded velocity), then the playerstate (follow copy or physics), then
   every other entity (copies of the playerstate or a player).

Then it writes the message's bits in parse order. The encoder parses the original bits first, recording every value,
then replays exactly the decoder's order. This is what lets the physics use values that appear *later* in the
message than the float being predicted. A parse that fails part-way is rolled back through a journal, so the model is
untouched when a message is stored raw.

### Modelling and coding a value

- **Arithmetic coder:** a carry-less 32-bit binary coder (lpaq style), with 16-bit probabilities.
- **Context mixing:** each binary decision is predicted by three hashed context models in a table of 2^24 entries
  (64 MB: a probability and a count each, adapting at `2/(2n+3)`, count capped at 255). A logistic mixer combines
  them, with one integer weight set per (context, role).
- **A value of n bits** is coded in stages, each with its own role and contexts:
  1. "Equal to the last value in this slot?" (the slot is the entity number or the playerstate). This one bit is
     what makes repeated fields and steady steps nearly free.
  2. If not, the bit length of the residual (a 6-bit tree).
  3. The bits below the leading one, with context from the first few.
- **Floats** are coded as the difference of their **order-preserving integers** (`ford`: the float's bits mapped so
  that integer order is float order), zigzag-coded. A near prediction gives a small residual at any exponent.
- **The default float prediction** (non-players): position = `base + (v + a·dt/2)·dt` and velocity = `v + a·dt`,
  with acceleration from the last two velocities and dt from the entity's own trajectory clock.

Where the bytes went in model 3: on the spectator demo, the mantissa stage was 54% of the coded stream, the length
tree 28%, the equal bits 7% and flags 12%. The largest single contexts were entity positions (16%), yaw (8%), the
first velocity component (13%), pitch (6%) and `trTime` (4%).

### Determinism

The decoder has to repeat the encoder's float arithmetic bit for bit, on any machine, forever:

- The model uses integers and IEEE doubles only. No fused multiply-add: the C version needed `-ffp-contract=off`, and
  GCC 15 ignores `#pragma STDC FP_CONTRACT OFF`. Rust never fuses unless asked. 32-bit builds use SSE2, not x87.
  Sine and cosine are dmpack's own polynomials, not the C library's.
- **A miscompiled build passes its own self-check.** With FMA allowed (`-O3 -march=native`), x87 maths,
  `-ffast-math` or a changed rounding mode, the C version packed and unpacked fine within one binary. But its files
  failed to decode in a correct build (3 of 4 test demos with FMA). The encoder and decoder share the same error, so
  only a cross-build test finds it. The Rust version is tested across four builds (release, debug with overflow
  checks, `target-cpu=native`, 32-bit).
- **NaN bits differ between CPUs:** `inf - inf` is `0xFFC00000` on x86 and `0x7FC00000` on ARM. Three predictions
  could feed a NaN into `ford`. Model 5 replaces a NaN result with fixed bits; v1 stores such a message raw. Only
  crafted demos (infinite coordinates) can trigger it.

Cross-CPU decoding is designed for but not yet tested on real ARM hardware. Treat it as a claim to test, not a fact.

### v1: the simpler design

v1 needs no arithmetic coder. Every context (each field, flag, string...) gets its own byte stream. Each value is
stored as the zigzag difference from a simple prediction (last value, server time, or for floats
`ford(base + velocity·dt)`), split into byte planes. All streams then go through LZMA. It is 1.4-2.9 times the size
of v2 on ordinary demos but decodes about seven times faster. `dmpack.py` is a 765-line Python version of it: a good
starting point if you want the idea without the machinery.

### Choosing v1 or v2

The packer builds v2 and checks it by decoding. It then builds v1 as well when v1 could win, and keeps the smaller.
On the 61 demos this choice saved 6.28 MB, all on the two unusual demos (frames that repeat, or very small
messages); elsewhere v2 always wins.

**Learned:**
- **Building v1 for every file triples pack time** (23.4 s against 7.65 s on the spectator demo) and raises memory to
  870 MB, for no gain on ordinary demos. So v1 is only built when a trial says it could win.
- **Judging from the first megabyte failed twice.** On the 15 MB siege demo the key only arrives at intermission, so
  the first megabyte looked like ciphertext and suggested v1: 12.6 s and 496 MB instead of 5.9 s and 184 MB.
  **Spliced demos** (two recordings joined) defeat any look at the start alone: one kept v2 at 60% larger than v1.
- **The trial now packs three 1 MB windows** (at the start, middle and three quarters, cut at whole records) with v1.
  It scales each to the file's size and compares them with the full v2 result, which is already built and knows the
  keys. v1 is built when the smallest estimate is within 125% of v2. The estimates come within about 10% of the real
  v1. Files up to 2 MB always build both.

If nothing structured round-trips, the packer stores raw LZMA and checks that too; if even raw fails, the pack fails
and nothing is written. The fallback order is v2, then v1, then raw, whatever the flags. `--exhaustive` always builds
both, `--v2` keeps v2 whenever it round-trips, and `--v1` never tries v2. The Cargo features `force-v1` and
`force-raw` force the fallback paths in test builds.

## Ideas that did not pay, and open ideas

| Idea | Result |
|---|---|
| Zero every entity int on a zero bit, as the engine does | +3 to +8 KB per demo; only `eType` is zeroed, for correctness |
| Unpack the 7-bit ciphertext to bytes before LZMA | +642 bytes over 53 clips |
| Build v1 for every file | no gain on ordinary demos; 3× pack time, 870 MB |
| Choose v1/v2 from the first megabyte | wrong on key-at-the-end and spliced demos |
| Search LZMA `lc`/`pb` per file | 3 KB over 56 files; one fixed setting taken instead |
| Rounded-velocity physics on a first-person demo alone | 115 bytes worse there; kept, since it saves 60.9 KB overall |
| A Huffman table retuned for JK2 (in the engine source, commented out) | "gain was minimal", per the engine's own comment |
| **Open:** predict the tail length from the parse position | up to 4.2% on small-message demos; untried |
| **Open:** a closer pmove for the recorder (friction, jumps, stairs) | untried |
| **Open:** defer integral positions to the second pass | unmeasured |
| **Open:** a shared dictionary for many short clips | 12.5% of the clips' text part; costs standalone files |

## Take this piece

| Path | What it is |
|---|---|
| `tools/demo/dmpack-rs/` | The program and the reference implementation (Rust). It writes v2 model 5 and reads every earlier model. `main.rs`: CLI and container; `common.rs`: SHA-256, LZMA, bits; `v1.rs`, `v2.rs`: the two coders (`v2.rs` holds the physics, contexts and predictions); `dm26_tables.rs`: the generated field tables. |
| `tools/demo/dmpack.c`, `dmz2.h` | The earlier C version, frozen at v2 model 3. Its comments explain much of the model. |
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

- **pack** builds v2, and v1 too where it could win (see "Choosing v1 or v2"). Both are verified by decoding and the
  smaller is kept; raw LZMA is the last resort. `--exhaustive` always builds both formats; `--fast` (LZMA preset 9
  instead of 9e) costs 0.2-0.3% of size for up to 30% less time.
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

## The .dmz container

The Rust crate is normative. The C version writes and reads the same format up to v2 model 3, byte for byte, except
on a demo with a `-0.0` grid angle (C falls back to v1, Rust writes v2). Both read each other's files. All integers
are little-endian.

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
stream must be complete (end marker present) and exactly the rest of its input.

### Mode 1: raw

The header, then LZMA of the whole original file (lc 3, pb 2). The last-resort fallback.

### Mode 0: v1 streams

The header; the 8-byte fingerprint; `u32 toc_compressed_len`; `u32 stream_count`; LZMA(toc) with lc 3, pb 2;
LZMA(body) with lc 0, pb 0.

- **TOC.** One entry per stream, sorted by name: `u8 name_len, name, u32 length`. The body is all the streams
  concatenated in TOC order.
- **Streams** are named like `e.F6` (entity float field 6), `p.c12.0` (playerstate change flag 12 when it was 0 last
  time) or `M.seq`. A value of n bits is stored as ceil(n/8) bytes: byte b goes to stream `name#b`, and plane 0 has
  no suffix.

After the end message every stream must be used up exactly (the trailer stream is the rest), and a TOC name may not
contain a NUL byte. The v1 packer stores a message raw when a float prediction gives NaN, an area mask is over 32
bytes, or a configstring index is 1700 or more. `dmpack.py` implements mode 0 with the same rules.

### Mode 2: v2

1. the header;
2. the 8-byte fingerprint (model 5; models 3 and 4 for older files);
3. `u8 key_count`, then `key_count` 32-byte keys (the encrypted spec info keys);
4. `u32 ac_len`, then the arithmetic-coded stream;
5. LZMA of the byte stream: text bytes, raw message payloads and the trailer, in the order the decoder consumes
   them (model 5: lc 2, pb 0; models 3 and 4: lc 3, pb 2).

For each message, `M.kind` comes first: 0 = parsed, 1 = raw, 2 = end. Then `M.seq` (predicted as the previous + 1);
for raw messages `M.rawlen`, with the payload in the byte stream; for parsed messages the parse, then `M.tailn` and
the tail bits. The decoder ends with every coder byte read and none past the end: it reads 4 bytes ahead and the
encoder flushes 4.

In the byte stream, the opening quote of an `encs`/`encb` payload is followed by a flag byte: 0 = stored as is; k =
key k, followed by `u16 L` and the L plaintext bytes.

### Model versions

The decoder takes its coding switches (`v2::Cfg`) from the fingerprint, so older files decode exactly as before.

- **Model 4** over model 3, each measured alone over the 61 demos:

  | Change | Bytes |
  |---|---|
  | `origin`/`origin2` copy `pos.trBase` | −1,588,002 |
  | The recorder's movement through the physics | −224,358 |
  | Rounded velocities through the physics | −60,910 |
  | Playerstate view angles through the angle-step coder | −24,900 |
  | A zero `eType` resets the model's `eType` | +873 |

  It adds two zero-width records (`K_PSBEGIN`, `K_IZERO`) and new contexts after every model 3 name, so model 3
  context ids are unchanged. Model 3 → model 4 (v2 alone) was 1.7% smaller on the four tuning demos and 14.3% on
  four unseen ones, and smaller on all 20 demos compared. That is no sign of fitting to the tuning set.
- **Model 5** over model 4: fixed NaN bits in two predictions, a parsed message capped at 49,152 bytes (the engine's
  `MAX_MSGLEN`) and 2 × 49,152 × 8 + 1,024 records (longer ones are stored raw), and the byte stream at lc 2, pb 0.

`DMPACK_WRITE_MODEL=4` writes model 4; `DMPACK_WRITE_MODEL=3 dmpack pack --v2` writes model 3, byte-identical to the
C version. Any other value is refused. An experiments build (`--features experiments`) with a non-default
`DMPACK_M4_MASK` writes the fingerprint `sha256("dmz-model-<V>-mask-<m>:" + TABLES_SHA)[:8]`, which normal builds
refuse.

## Limits and open issues

**Damaged files.** Output is never held whole; it is hashed as it is produced. `verify` discards it, the packer's
self-check compares it with the input as it comes, and `unpack` streams it to a temporary file that is renamed into
place only after the size and SHA-256 match. The v2 byte stream and raw mode are read on demand, so memory does not
grow with the size a header claims. Time grows with the output, as for a genuine file of that size. Memory is the v2
model (about 120 MB), the LZMA dictionary (64 MB), one message and, in v1, the decoded streams.

These are refused (exit 2):
- **Header size:** an original over 16 GiB.
- **Coder stream:** more than 8 bytes read past its end; at the end, any coder byte left unread.
- **Entity groups:** more than 16,384 in one message (a real message has about 1,026 at most). The packer stores
  such a message raw instead.
- **Model 5 messages:** a parsed message over 49,152 bytes or over its record limit.
- **Remaining output:** a tail or raw length that exceeds the output the header size still allows.
- **LZMA streams:** a cut stream, or bytes after the end marker.
- **v1 table of contents:** duplicate names, names with a NUL, trailing bytes, plane suffixes other than
  `#1`–`#3`; lengths summing to more than 8 × size + 64 MiB; a body that does not end exactly where the table says;
  streams not used up at the end; a message kind above 2.
- **Memory:** a failed allocation is a refusal, never an abort.

**Open.**
- Cross-CPU decoding is designed for (see Determinism) but not yet tested on a second architecture.
- Never seen in a real demo, so tested only on made-up data: `encb`, vehicle riding, `svc_download`.
- No per-part breakdown of model 5's output exists; the figures above for where the coded bytes go are model 3's.
- The C and Python versions are frozen; only the Rust program gains new models.
- A startup self-test (a known input packed and compared) would catch a miscompiled build; not yet added.

## Further reading

- The source in `tools/demo/dmpack-rs/src/`: `v2.rs` holds the model, and its comments name each context and
  prediction.
- The engine side: `codemp/qcommon/msg.cpp` (field tables, delta coding, the bit writer), `huffman.cpp`,
  `codemp/client/cl_parse.cpp` and `cl_main.cpp` (parsing and recording), `codemp/server/sv_snapshot.cpp`.
