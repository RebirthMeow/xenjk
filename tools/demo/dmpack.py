"""Lossless repacker for Jedi Academy dm_26 demos (reference version).

This file implements format v1 (container modes 0 and 1). dmpack.c is the
canonical tool: it writes v2 (mode 2, arithmetic coded, about half the size of
v1) by default, still reads and writes v1 (pack --v1), and reads this file's
output. The v1 model (contexts, predictors, MODEL_VERSION) lives in both files
and must change in both together; v2 exists only in dmpack.c and dmz2.h.

    python tools/demo/dmpack.py pack   in.dm_26  out.dmz
    python tools/demo/dmpack.py unpack in.dmz    out.dm_26
    python tools/demo/dmpack.py test   demo.dm_26 [...]   (round trip + size table)

How it works
------------
A dm_26 message is a bit stream written by MSG_WriteBits: the low (n & 7) bits of
each value raw, then each whole byte through a fixed Huffman code. The packer
walks every message with a mirror of the client parser (cl_parse.cpp, msg.cpp)
and records each MSG_ReadBits call as (width, raw value) under a context name
(field, flag, string...). Writing those reads back through the same raw-bit and
Huffman rules reproduces the message bit for bit, whatever the values mean, so
a parse that misreads a mod's fields costs ratio, never correctness.

Values go into one stream per context, split into byte planes, optionally as a
difference from the last value seen in the same slot (entity field, playerstate
field, server time...). The streams are then compressed with LZMA. The unpacker
runs the same parser, pulling values from the streams instead of bits, so its
control flow sees exactly the same values.

Safety: a message the parser cannot finish (overrun, unknown command, NYT code)
is stored raw; the packer unpacks its own output in memory and stores the whole
file raw (LZMA) if anything differs; the container carries a SHA-256 of the
original that unpack checks.
"""
import hashlib
import lzma
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dm26_tables import ENTITY_FIELDS, PLAYER_FIELDS, PILOT_FIELDS, VEHICLE_FIELDS, HUFF_CODES, TABLES_SHA  # noqa: E402

MAGIC = b"DMZ1"
# Bump on any change to contexts, predictors or stream layout: a .dmz decodes only
# with the exact model that wrote it, and the header records which one that was.
MODEL_VERSION = 1
GENTITYNUM_BITS = 10
MAX_GENTITIES = 1 << GENTITYNUM_BITS
PACKET_MASK = 31
FLOAT_INT_BITS = 13
STAT_WEAPONS = 4
MAX_WEAPONS = 19
SVC_NOP, SVC_GAMESTATE, SVC_CONFIGSTRING, SVC_BASELINE = 1, 2, 3, 4
SVC_SERVERCOMMAND, SVC_DOWNLOAD, SVC_SNAPSHOT, SVC_SETGAME, SVC_MAPCHANGE, SVC_EOF = 5, 6, 7, 8, 9, 10


def _model_fingerprint():
    # same formula in dmpack.c: sha256("dmz-model-<version>:<tables sha>"), first 8 bytes
    return hashlib.sha256(f"dmz-model-{MODEL_VERSION}:{TABLES_SHA}".encode()).digest()[:8]


MODEL_FP = _model_fingerprint()


class Fail(Exception):
    """The parser cannot reproduce this message; it is stored raw."""


# ---------------------------------------------------------------- Huffman

HUFF_ENC = []
HUFF_DEC = [None] * 2048
for _sym, _code in enumerate(HUFF_CODES):
    _v = sum(int(b) << i for i, b in enumerate(_code))
    _n = len(_code)
    HUFF_ENC.append((_v, _n))
    for _hi in range(1 << (11 - _n)):
        HUFF_DEC[_v | (_hi << _n)] = (_sym, _n)


class BitReader:
    def __init__(self, data):
        self.d = bytes(data) + b"\0\0\0\0\0\0"
        self.n = len(data) * 8
        self.pos = 0

    def raw(self, k):
        p = self.pos
        if p + k > self.n:
            raise Fail("overrun")
        self.pos = p + k
        return (int.from_bytes(self.d[p >> 3:(p >> 3) + 6], "little") >> (p & 7)) & ((1 << k) - 1)

    def read(self, nbits):
        nb = nbits & 7
        v = self.raw(nb) if nb else 0
        d = self.d
        for i in range((nbits - nb) >> 3):
            p = self.pos
            e = HUFF_DEC[(int.from_bytes(d[p >> 3:(p >> 3) + 3], "little") >> (p & 7)) & 0x7FF]
            if e is None or p + e[1] > self.n:
                raise Fail("bad huffman code")
            self.pos = p + e[1]
            v |= e[0] << (nb + 8 * i)
        return v


class BitWriter:
    def __init__(self):
        self.out = bytearray()
        self.acc = 0
        self.nacc = 0

    def raw(self, v, k):
        self.acc |= v << self.nacc
        self.nacc += k
        while self.nacc >= 8:
            self.out.append(self.acc & 255)
            self.acc >>= 8
            self.nacc -= 8

    def write(self, nbits, v):
        nb = nbits & 7
        if nb:
            self.raw(v & ((1 << nb) - 1), nb)
            v >>= nb
        for _ in range((nbits - nb) >> 3):
            self.raw(*HUFF_ENC[v & 255])
            v >>= 8

    def finish(self):
        if self.nacc:
            raise Fail("unaligned message end")
        return bytes(self.out)


# ---------------------------------------------------------------- streams

class Streams:
    """Named value streams. A value of n bits is stored as ceil(n/8) bytes, one per byte plane."""

    def __init__(self, data=None):
        self.s = data if data is not None else {}
        self.cur = {}

    def put(self, ctx, n, v):
        w = (n + 7) >> 3
        s = self.s
        for b in range(w):
            key = ctx if b == 0 else f"{ctx}#{b}"
            buf = s.get(key)
            if buf is None:
                buf = s[key] = bytearray()
            buf.append((v >> (8 * b)) & 255)

    def get(self, ctx, n):
        w = (n + 7) >> 3
        v = 0
        for b in range(w):
            key = ctx if b == 0 else f"{ctx}#{b}"
            c = self.cur.get(key, 0)
            try:
                v |= self.s[key][c] << (8 * b)
            except (KeyError, IndexError):
                raise Fail(f"stream {key} exhausted")
            self.cur[key] = c + 1
        return v

    def put_bytes(self, ctx, data):
        self.s.setdefault(ctx, bytearray()).extend(data)

    def get_bytes(self, ctx, n):
        c = self.cur.get(ctx, 0)
        out = bytes(self.s.get(ctx, b"")[c:c + n])
        if len(out) != n:
            raise Fail(f"stream {ctx} exhausted")
        self.cur[ctx] = c + n
        return out


def _ord(v):
    """IEEE float bits -> unsigned int with the same order as the float values."""
    return (~v & 0xFFFFFFFF) if v & 0x80000000 else v | 0x80000000


def _unord(o):
    return (~o & 0xFFFFFFFF) if not o & 0x80000000 else o & 0x7FFFFFFF


def _zig(d, n):
    """n-bit two's complement difference -> zigzag (small magnitudes -> small values)."""
    if d >> (n - 1):
        return ((((1 << n) - d) << 1) - 1) & ((1 << n) - 1)
    return d << 1


def _unzig(z, n):
    return ((-((z + 1) >> 1)) if z & 1 else (z >> 1)) & ((1 << n) - 1)


class PackIO:
    """Pack side: values come from the message bits, go to a per-message pending list.

    R(n, ctx, pred): with a prediction the stream gets the zigzag difference.
    RF(ctx, pred):   32-bit float bits, difference taken in float order."""

    def __init__(self, reader, pending):
        self.r = reader
        self.p = pending

    def R(self, n, ctx, pred=None):
        v = self.r.read(n)
        self.p.append((ctx, n, v if pred is None else _zig((v - pred) & ((1 << n) - 1), n)))
        return v

    def RF(self, ctx, pred):
        v = self.r.read(32)
        self.p.append((ctx, 32, _zig((_ord(v) - _ord(pred)) & 0xFFFFFFFF, 32)))
        return v


class UnpackIO:
    """Unpack side: values come from the streams, go to the message bits."""

    def __init__(self, streams, writer):
        self.s = streams
        self.w = writer

    def R(self, n, ctx, pred=None):
        v = self.s.get(ctx, n)
        if pred is not None:
            v = (_unzig(v, n) + pred) & ((1 << n) - 1)
        self.w.write(n, v)
        return v

    def RF(self, ctx, pred):
        v = _unord((_unzig(self.s.get(ctx, 32), 32) + _ord(pred)) & 0xFFFFFFFF)
        self.w.write(32, v)
        return v


# ---------------------------------------------------------------- parser state

class Snap:
    __slots__ = ("valid", "messageNum", "ps", "vps")

    def __init__(self, valid=False, messageNum=0, ps=None, vps=None):
        self.valid = valid
        self.messageNum = messageNum
        self.ps = ps or {}
        self.vps = vps or {}


class State:
    """Everything the parser remembers between messages, with an undo journal so a
    message that fails part way leaves no trace (the unpacker never parses it)."""

    def __init__(self):
        self.last = {}           # prediction slots
        self.snaps = [Snap() for _ in range(PACKET_MASK + 1)]
        self.snap_msg = 0        # cl.snap.messageNum
        self.seq = 0             # clc.serverMessageSequence
        self.journal = None

    def get(self, key, default=0):
        return self.last.get(key, default)

    def set(self, key, v):
        if self.journal is not None:
            self.journal.append(("last", key, self.last.get(key, _MISSING)))
        self.last[key] = v

    def set_snap(self, i, snap):
        if self.journal is not None:
            self.journal.append(("snap", i, self.snaps[i]))
        self.snaps[i] = snap

    def set_attr(self, name, v):
        if self.journal is not None:
            self.journal.append(("attr", name, getattr(self, name)))
        setattr(self, name, v)

    def begin(self):
        self.journal = []

    def commit(self):
        self.journal = None

    def rollback(self):
        for kind, key, old in reversed(self.journal):
            if kind == "last":
                if old is _MISSING:
                    del self.last[key]
                else:
                    self.last[key] = old
            elif kind == "snap":
                self.snaps[key] = old
            else:
                setattr(self, key, old)
        self.journal = None


_MISSING = object()


def Rp(io, st, n, ctx, key):
    """Read a value predicted by the last value in slot `key` (stored as the difference)."""
    v = io.R(n, ctx, st.get(key))
    st.set(key, v)
    return v


# ---------------------------------------------------------------- message parser

def read_string(io, ctx, limit, big):
    # MSG_ReadString loops while l <= limit-1, MSG_ReadBigString while l < limit-1
    n = 0
    while True:
        c = io.R(8, ctx)
        if c == 0:
            break
        n += 1
        if (n > limit - 1) if not big else (n >= limit - 1):
            break


def _f(bits):
    return struct.unpack("<f", struct.pack("<I", bits))[0]


def _bits(x):
    try:
        return struct.unpack("<I", struct.pack("<f", x))[0]
    except (OverflowError, struct.error):
        return None


def _trunc_pred(bits):
    x = _f(bits)
    if x == x and abs(x) < 4096 and x == int(x):
        return int(x) + 4096
    return 4096


ENT_INDEX = {name: i for i, (name, _) in enumerate(ENTITY_FIELDS)}
PS_INDEX = {name: i for i, (name, _) in enumerate(PLAYER_FIELDS)}
# position components predicted as base + velocity * elapsed time: field -> (velocity field)
ENT_EXTRAP = {ENT_INDEX[f"pos.trBase[{k}]"]: ENT_INDEX[f"pos.trDelta[{k}]"] for k in range(3)}
PS_EXTRAP = {f"origin[{k}]": f"velocity[{k}]" for k in range(3)}


def float_pred(st, slot, vslot, tslot, now):
    """Prediction for a float slot: its last value, moved along its velocity slot
    for the time since it was last set, when a velocity is known. Also says whether the
    arithmetic made a NaN: its bits differ between CPUs, so the packer stores that message raw
    (see read_float); old files decode as before."""
    base = st.get(slot)
    if vslot is None or now is None:
        return base, False
    vel = _f(st.get(vslot))
    dt = now - st.get(tslot, now)
    if not vel or not dt or vel != vel or dt < 0 or dt > 1000:
        return base, False
    x = _f(base) + vel * dt / 1000.0
    b = _bits(x)
    return base if b is None else b, x != x


def read_float(io, st, tag, i, slot, vslot, tslot, now):
    """One changed float field. Returns its new bits; keeps the slot and its time current."""
    if io.R(1, f"{tag}.f{i}") == 0:  # integral float
        tr = io.R(FLOAT_INT_BITS, f"{tag}.t{i}", _trunc_pred(st.get(slot)))
        v = _bits(float(tr - 4096))
    else:
        pred, nan = float_pred(st, slot, vslot, tslot, now)
        if nan and isinstance(io, PackIO):
            raise Fail("non-finite prediction")
        v = io.RF(f"{tag}.F{i}", pred)
    st.set(slot, v)
    if tslot is not None and now is not None:
        st.set(tslot, now)
    return v


def read_delta_entity(io, st, num):
    if io.R(1, "e.rm"):
        return
    if not io.R(1, "e.nd"):
        return
    lc = io.R(8, "e.lc")
    if lc > len(ENTITY_FIELDS):
        raise Fail("entity lc")
    for i in range(lc):
        bits = ENTITY_FIELDS[i][1]
        # changed flags split by whether this entity's field changed last time it was sent
        ckey = ("ec", num, i)
        changed = io.R(1, f"e.c{i}.{st.get(ckey)}")
        st.set(ckey, changed)
        if not changed:
            continue
        if bits == 0:
            slot = ("ef", num, i)
            if not io.R(1, f"e.z{i}"):
                st.set(slot, 0)
                continue
            # positions move along the trajectory's own clock (pos.trTime, field 0, read first)
            vi = ENT_EXTRAP.get(i)
            read_float(io, st, "e", i, slot, ("ef", num, vi) if vi is not None else None,
                       ("et", num, i), st.get(("ev", num, 0), None))
        else:
            if io.R(1, f"e.z{i}"):
                Rp(io, st, abs(bits), f"e.v{i}", ("ev", num, i))


def read_delta_ps(io, st, frm, vehicle):
    if vehicle:
        fields, tag = VEHICLE_FIELDS, "v"
    else:
        pilot = io.R(1, "p.pilot")
        fields, tag = (PILOT_FIELDS, "q") if pilot else (PLAYER_FIELDS, "p")
    slot = "vps" if vehicle else "ps"
    to = dict(frm)
    lc = io.R(8, f"{tag}.lc")
    if lc > len(fields):
        raise Fail("ps lc")
    for i in range(lc):
        name, bits = fields[i]
        ckey = (slot, "c", name)
        changed = io.R(1, f"{tag}.c{i}.{st.get(ckey)}")
        st.set(ckey, changed)
        if not changed:
            continue
        if bits == 0:
            vname = PS_EXTRAP.get(name)
            to[name] = read_float(io, st, tag, i, (slot, "f", name),
                                  (slot, "f", vname) if vname else None, (slot, "ft", name),
                                  st.get((slot, "v", "commandTime"), None))
        else:
            to[name] = Rp(io, st, abs(bits), f"{tag}.v{i}", (slot, "v", name))
    if io.R(1, f"{tag}.arr"):
        if io.R(1, f"{tag}.st"):
            mask = io.R(16, f"{tag}.stm")
            for i in range(16):
                if mask >> i & 1:
                    Rp(io, st, MAX_WEAPONS if i == STAT_WEAPONS else 16, f"{tag}.st{i}", (slot, "st", i))
        for arr, width in (("pe", 16), ("am", 16), ("pw", 32)):
            if io.R(1, f"{tag}.{arr}"):
                mask = io.R(16, f"{tag}.{arr}m")
                for i in range(16):
                    if mask >> i & 1:
                        Rp(io, st, width, f"{tag}.{arr}{i}", (slot, arr, i))
    return to


def parse_snapshot(io, st):
    Rp(io, st, 32, "s.time", "s.time")
    dn = io.R(8, "s.delta")
    io.R(8, "s.flags")
    msgnum = st.seq
    delta = -1 if dn == 0 else msgnum - dn
    valid = False
    old = None
    if delta <= 0:
        valid = True
    else:
        old = st.snaps[delta & PACKET_MASK]
        if not old.valid:
            while (delta & PACKET_MASK) != (msgnum & PACKET_MASK) and not old.valid:
                delta += 1
                old = st.snaps[delta & PACKET_MASK]
        if old.valid and old.messageNum == delta:
            valid = True
    alen = io.R(8, "s.alen")
    if alen > 32 and isinstance(io, PackIO):
        raise Fail("area mask too long")  # the engine refuses it; stored raw
    for i in range(alen):
        Rp(io, st, 8, "s.area", ("area", i))
    ps = read_delta_ps(io, st, old.ps if old else {}, False)
    vps = {}
    if ps.get("m_iVehicleNum", 0):
        vps = read_delta_ps(io, st, old.vps if old else {}, True)
    prev = 0
    while True:
        num = io.R(GENTITYNUM_BITS, "s.num", prev)
        if num == MAX_GENTITIES - 1:
            break
        prev = num
        read_delta_entity(io, st, num)
    if valid:
        o = st.snap_msg + 1
        if msgnum - o >= PACKET_MASK + 1:
            o = msgnum - PACKET_MASK
        while o < msgnum:
            s = st.snaps[o & PACKET_MASK]
            if s.valid:
                st.set_snap(o & PACKET_MASK, Snap(False, s.messageNum, s.ps, s.vps))
            o += 1
        st.set_snap(msgnum & PACKET_MASK, Snap(True, msgnum, ps, vps))
        st.set_attr("snap_msg", msgnum)


def parse_gamestate(io, st):
    # CL_ClearState
    for i in range(PACKET_MASK + 1):
        if st.snaps[i].valid or st.snaps[i].ps:
            st.set_snap(i, Snap())
    st.set_attr("snap_msg", 0)
    Rp(io, st, 32, "g.cseq", "c.seq")
    prev = -1
    while True:
        cmd = io.R(8, "g.cmd")
        if cmd == SVC_EOF:
            break
        if cmd == SVC_CONFIGSTRING:
            i = io.R(16, "g.csi", (prev + 1) & 0xFFFF)
            if i >= 1700 and isinstance(io, PackIO):
                raise Fail("configstring index out of range")  # MAX_CONFIGSTRINGS; stored raw
            prev = i
            read_string(io, "g.cs", 8192, True)
        elif cmd == SVC_BASELINE:
            num = io.R(GENTITYNUM_BITS, "g.bnum")
            read_delta_entity(io, st, num)
        else:
            raise Fail("bad gamestate command")
    io.R(32, "g.client")
    io.R(32, "g.feed")
    io.R(16, "g.rmg")


def parse_message(io, st):
    Rp(io, st, 32, "m.ack", "m.ack")
    while True:
        cmd = io.R(8, "m.cmd")
        if cmd == SVC_EOF:
            return
        if cmd == SVC_NOP or cmd == SVC_MAPCHANGE:
            continue
        if cmd == SVC_SERVERCOMMAND:
            Rp(io, st, 32, "c.seq", "c.seq")
            read_string(io, "c.str", 1024, False)
        elif cmd == SVC_SNAPSHOT:
            parse_snapshot(io, st)
        elif cmd == SVC_GAMESTATE:
            parse_gamestate(io, st)
        elif cmd == SVC_SETGAME:
            for _ in range(64):
                if io.R(8, "m.game") == 0:
                    break
        else:
            raise Fail(f"unsupported command {cmd}")


# ---------------------------------------------------------------- container

def frame(data):
    """Split a dm_26 file into (seq, payload) messages and the unframed trailer."""
    msgs = []
    pos = 0
    size = len(data)
    while pos + 8 <= size:
        seq, ln = struct.unpack_from("<ii", data, pos)
        if ln < 0 or pos + 8 + ln > size:
            break
        msgs.append((seq, data[pos + 8:pos + 8 + ln]))
        pos += 8 + ln
    return msgs, data[pos:]


def pack_streams(data):
    msgs, trailer = frame(data)
    S = Streams()
    st = State()
    prev_seq = 0
    stats = {"parsed": 0, "raw": 0, "tail_bytes": 0}
    for seq, payload in msgs:
        S.put("M.seq", 32, (seq - prev_seq - 1) & 0xFFFFFFFF)
        prev_seq = seq
        st.seq = seq
        pending = []
        reader = BitReader(payload)
        st.begin()
        try:
            parse_message(PackIO(reader, pending), st)
        except (Fail, IndexError, KeyError):
            st.rollback()
            S.put("M.kind", 8, 1)
            S.put("M.rawlen", 32, len(payload))
            S.put_bytes("M.raw", payload)
            stats["raw"] += 1
            continue
        st.commit()
        S.put("M.kind", 8, 0)
        for ctx, n, v in pending:
            S.put(ctx, n, v)
        tail = reader.n - reader.pos
        stats["parsed"] += 1
        stats["tail_bytes"] += tail // 8
        S.put("M.tailn", 32, tail)
        while tail > 0:
            k = min(tail, 24)
            S.put("M.tail", k, reader.raw(k))
            tail -= k
    S.put("M.kind", 8, 2)  # end of messages
    S.put_bytes("M.trailer", trailer)
    return S.s, stats


def unpack_streams(streams):
    S = Streams(streams)
    st = State()
    out = bytearray()
    prev_seq = 0
    while True:
        kind = S.get("M.kind", 8)
        if kind == 2:
            break
        seq = (prev_seq + 1 + S.get("M.seq", 32)) & 0xFFFFFFFF
        seq = seq - (1 << 32) if seq >= 1 << 31 else seq
        prev_seq = seq
        st.seq = seq
        if kind == 1:
            n = S.get("M.rawlen", 32)
            payload = S.get_bytes("M.raw", n)
        else:
            w = BitWriter()
            parse_message(UnpackIO(S, w), st)
            tail = S.get("M.tailn", 32)
            while tail > 0:
                k = min(tail, 24)
                w.raw(S.get("M.tail", k), k)
                tail -= k
            payload = w.finish()
        out += struct.pack("<ii", seq, len(payload)) + payload
    out += S.get_bytes("M.trailer", len(S.s.get("M.trailer", b"")))
    return bytes(out)


def _lz(b, lc=3, pb=2):
    # a dictionary no larger than the input keeps small inputs fast; LZMA2 chunks
    # carry lc/lp/pb, and the decoder's 64 MB dictionary reads any smaller one
    d = 4096
    while d < len(b) and d < (64 << 20):
        d <<= 1
    filters = [{"id": lzma.FILTER_LZMA2, "preset": 9 | lzma.PRESET_EXTREME, "dict_size": d,
                "lc": lc, "lp": 0, "pb": pb}]
    return lzma.compress(bytes(b), format=lzma.FORMAT_RAW, filters=filters)


def _unlz(b):
    return lzma.decompress(b, format=lzma.FORMAT_RAW,
                           filters=[{"id": lzma.FILTER_LZMA2, "dict_size": 64 << 20}])


def encode_container(streams, orig):
    """Header, then a table of stream names and lengths, then every stream
    concatenated in name order (related streams sit next to each other) as one
    LZMA2 block with literal context bits off (the data is binary planes, not text)."""
    names = sorted(streams)
    toc = bytearray()
    for name in names:
        nb = name.encode()
        toc += struct.pack("<B", len(nb)) + nb + struct.pack("<I", len(streams[name]))
    toc_c = _lz(toc)
    body = _lz(b"".join(bytes(streams[n]) for n in names), lc=0, pb=0)
    head = MAGIC + struct.pack("<BQ", 0, len(orig)) + hashlib.sha256(orig).digest() + MODEL_FP
    return head + struct.pack("<II", len(toc_c), len(names)) + toc_c + body


def decode_container(blob):
    if blob[:4] != MAGIC:
        raise ValueError("not a DMZ1 file")
    mode, size = struct.unpack_from("<BQ", blob, 4)
    digest = blob[13:45]
    pos = 45
    if mode == 1:
        data = _unlz(blob[pos:])
    elif mode == 2:
        raise ValueError("this is a v2 (arithmetic-coded) file; only dmpack.exe reads it")
    elif mode != 0:
        raise ValueError(f"unknown mode {mode}")
    else:
        if blob[pos:pos + 8] != MODEL_FP:
            raise ValueError(f"packed with a different model (needs model {blob[pos:pos + 8].hex()}, "
                             f"this is {MODEL_FP.hex()}, version {MODEL_VERSION})")
        pos += 8
        tl, count = struct.unpack_from("<II", blob, pos)
        pos += 8
        toc = _unlz(blob[pos:pos + tl])
        body = _unlz(blob[pos + tl:])
        streams = {}
        t = 0
        b = 0
        for _ in range(count):
            nl = toc[t]
            name = toc[t + 1:t + 1 + nl].decode()
            (ln,) = struct.unpack_from("<I", toc, t + 1 + nl)
            t += 5 + nl
            streams[name] = body[b:b + ln]
            b += ln
        if b != len(body):
            raise ValueError("stream table does not cover the body")
        data = unpack_streams(streams)
    if len(data) != size or hashlib.sha256(data).digest() != digest:
        raise ValueError("unpacked data does not match the stored hash")
    return data


def pack(data):
    """Returns (container bytes, stats). Falls back to a raw LZMA container if the
    structured round trip is not exact."""
    try:
        streams, stats = pack_streams(data)
        blob = encode_container(streams, data)
        if decode_container(blob) == data:
            stats["mode"] = "streams"
            return blob, stats
        why = "round trip mismatch"
    except Exception as e:  # any failure: keep the file intact
        why = f"{type(e).__name__}: {e}"
    head = MAGIC + struct.pack("<BQ", 1, len(data)) + hashlib.sha256(data).digest()
    return head + _lz(data), {"mode": "raw", "why": why}


def main(argv):
    if len(argv) >= 3 and argv[0] in ("pack", "unpack"):
        src, dst = argv[1], argv[2]
        data = open(src, "rb").read()
        if argv[0] == "pack":
            blob, stats = pack(data)
            open(dst, "wb").write(blob)
            print(f"{len(data)} -> {len(blob)} bytes ({100 * len(blob) / max(1, len(data)):.1f}%) {stats}")
        else:
            out = decode_container(data)
            open(dst, "wb").write(out)
            print(f"{len(data)} -> {len(out)} bytes, hash ok")
        return 0
    if len(argv) >= 2 and argv[0] == "test":
        import time
        tot = [0, 0, 0]
        bad = 0
        for path in argv[1:]:
            data = open(path, "rb").read()
            t0 = time.time()
            blob, stats = pack(data)
            t1 = time.time()
            ok = decode_container(blob) == data
            t2 = time.time()
            xz = len(lzma.compress(data, preset=9 | lzma.PRESET_EXTREME))
            tot[0] += len(data)
            tot[1] += xz
            tot[2] += len(blob)
            bad += not ok
            extra = stats.get("why") or f"msgs {stats['parsed']} parsed {stats['raw']} raw, tail {stats['tail_bytes']} B"
            print(f"{'OK ' if ok else 'BAD'} {len(data):>9} xz {xz:>8} ({100*xz/len(data):5.1f}%) dmz {len(blob):>8} "
                  f"({100*len(blob)/len(data):5.1f}%, {100*len(blob)/xz:5.1f}% of xz) pack {t1-t0:5.1f}s unpack {t2-t1:5.1f}s "
                  f"{stats['mode']} {extra}  {os.path.basename(path)[:50]}")
        print(f"TOTAL {tot[0]} xz {tot[1]} ({100*tot[1]/tot[0]:.1f}%) dmz {tot[2]} ({100*tot[2]/tot[0]:.1f}%, "
              f"{100*tot[2]/tot[1]:.1f}% of xz), {bad} bad")
        return 1 if bad else 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
