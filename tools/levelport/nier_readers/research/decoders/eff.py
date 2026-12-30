#!/usr/bin/env python3
"""eff.py -- open the visual-effect containers and resolve motion_fx's EffNo.

WHY THIS EXISTS
---------------
`research/data/motion_fx.json` says which visual effects each of 700 animation
clips spawns and when, as `{"EffNo": "536", "EffDataId": "65551", "Scale": "1",
"at": "0", "PartsNo": "-1"}`. Until now nothing said what EffNo or EffDataId
POINTED AT. This resolves both, from the install, with no live session.

WHAT THE FORMAT IS
------------------
`.eff` is the same `DAT\\0` container the `cpk.py` -> DAT -> `bxm.py` chain
already opens, so getting inside costs nothing new. 901 of them ship across
`data000.cpk` (129) and `data010.cpk` (772). Each holds:

  * N numbered `.est` files -- `000.est`, `005.est`, ... -- each with magic
    `EFF\\0`. These ARE the effects.
  * one `header.bxm`, an index whose rows are `<data id="000" sst="0"/>`.

`pl000f.eff` is 2B's: 178 `.est` files with ids sparse over 0..910.

THE MAPPING, which is the useful part
-------------------------------------
**`EffNo` is the `.est` id, directly.** No table in between. `EffDataId` picks
the container. motion_fx uses exactly five:

**`EffDataId = (category << 16) | file_hex`**, category 1 = `pl`, 3 = `wp`. All
five ids motion_fx uses resolve, and 226 of their 227 EffNos are present in the
container the rule names:

```
EffDataId            distinct EffNo   container      present
65551  = 0x1000F          107         pl000f.eff     107/107   2B herself
258048 = 0x3F000           32         wpf000.eff      31/32    SMALL SWORDS
258560 = 0x3F200           26         wpf200.eff      26/26    large swords
259072 = 0x3F400           30         wpf400.eff      30/30    spears
259584 = 0x3F600           32         wpf600.eff      32/32    bracers
```

The weapon-class reading of the low half matches the digit convention INDEX.md
already proves three ways for `wp0<D>xx` -- 0 Small Swords, 2 Large, 4 Spears,
6 Bracers -- which is independent corroboration of the split.

**Derived by brute force, not guessed.** For each id, all 901 shipped `.eff`
files were searched for one containing EVERY EffNo fired against it. Three
resolved to exactly ONE container each (`wpf200`, `wpf400`, `wpf600`), and the
naming pattern those expose predicts the other two. The one absentee is EffNo 46
in `wpf000.eff` -- a dangling reference, the same shape as the ten sound events
`wwise.py` found `motion_fx.json` firing that the game never defines.

INSIDE AN `.est` -- the LAYOUT is solved, the FIELDS are not
------------------------------------------------------------
Header `EFF\\0`, u32 emitter count, a per-emitter array, then the record table.
The table start is NOT fixed -- it is `32 + 16 * ceil(emitters / 4)`, which
holds for every `.est` in all five containers with zero failures. Each record is

    u32   char[4] tag   u32 size   u32 offset

with the tag at +4, not +0. That framing is what makes the arithmetic close:
every emitter carries the SAME 27 slots in the SAME order (`SLOT_ORDER`, and
`MJCM` genuinely appears twice), unused ones at size 0, used blocks contiguous
from 0 -- and for a single-emitter effect

    data_base + max(offset + size) == len(est)      exactly, 31 of 31

which is the check that says the framing is right rather than merely
self-consistent. Multi-emitter effects do NOT close against one shared data
region, so each emitter evidently addresses its own; that is not solved.

**The particle semantics inside the blocks are NOT decoded, and are not close.**
The blocks are not arrays of floats -- `PART` is a packed mix of u8, u16 and
f32 (a typical one is `33 00 00 00 | 00 00 30 80 | ... | 00 00 80 3f`, where
only the trailing 1.0f reads as a float lane), so field extents cannot be
recovered by profiling alone. Separating them would need the behaviour they
produce, which means watching effects in the running game -- so despite being a
file format, this is the one part of the effect work that is NOT capture-free.
`tools/CAPTURE_PLAN.md` already called `.eff` the largest new-format job of the
three and the only one whose payoff is cosmetic rather than corrective.

What IS done: the container, the EffNo/EffDataId resolution, and the record
layout -- enough to pull any effect out as an addressable blob and to see which
of the 27 subsystems it uses, which is what `motion_fx.json` needed to stop
being a table of unresolvable numbers.

    python eff.py map                 # resolve every motion_fx effect
    python eff.py ls pl000f.eff       # the est ids in one container
    python eff.py show pl000f.eff 536 # one effect's record table

Everything machine-specific is in the WHERE THINGS LIVE block below: set `GAME`
or export `NIER_DATA`. `python tools/eff.py ...` still works and still writes
`tools/eff_map.json` into the lab -- see the shim there.
"""
import argparse
import collections
import json
import os
import struct
import sys

try:                                     # vendored as a subpackage
    from . import cpk
except ImportError:                      # this directory on sys.path (normal)
    import cpk

HERE = os.path.dirname(os.path.abspath(__file__))

# ---------------------------------------------------------------------------
# WHERE THINGS LIVE. Everything machine-specific in this module is in this
# block; nothing below it holds a path. Change these, or set NIER_DATA.
# ---------------------------------------------------------------------------

# SET THIS to your own NieR:Automata `data` directory, or export NIER_DATA.
# `find_eff()` reads it at CALL time, so reassigning `eff.GAME` works.
GAME = os.environ.get(
    "NIER_DATA", "")
EFF_CPKS = ("data000.cpk", "data010.cpk")

# The LAB-facing paths. `motion_effects()` and `cmd_map` are the only things
# here that read anything other than the game install; the format layer
# (container_for, dat_list, est_ids, est_layout, est_records) never touches it.
MOTION_FX = os.path.join(os.path.dirname(HERE), "data", "motion_fx.json")
MAP_JSON_DIR = HERE                      # where a relative `map --json` lands

# EffDataId is a packed (category, file) pair -- see container_for().
EFF_CATEGORY = {1: "pl", 3: "wp"}


def container_for(data_id):
    """EffDataId -> `.eff` file name.

    `EffDataId = (category << 16) | file_hex`, with the low half printed as four
    lowercase hex digits. Derived by brute force, not guessed: for each of the
    five ids motion_fx uses, all 901 shipped `.eff` files were searched for one
    containing EVERY EffNo fired against that id. Three resolved to exactly one
    container each -- `wpf200`, `wpf400`, `wpf600` for `0x3F200/400/600` -- and
    the pattern those expose then predicts `0x1000F -> pl000f` and
    `0x3F000 -> wpf000`, which is the Small Swords weapon set. Checked after the
    fact: 226 of the 227 EffNos are present in the container the rule names.
    """
    return "%s%04x.eff" % (EFF_CATEGORY.get(data_id >> 16, "cat%d" % (data_id >> 16)),
                           data_id & 0xFFFF)


def dat_list(blob):
    n, off_o, _, name_o, size_o = struct.unpack_from("<IIIII", blob, 4)
    offs = struct.unpack_from("<%dI" % n, blob, off_o)
    szs = struct.unpack_from("<%dI" % n, blob, size_o)
    nl, = struct.unpack_from("<I", blob, name_o)
    names = [blob[name_o + 4 + i * nl:name_o + 4 + (i + 1) * nl]
             .split(b"\0")[0].decode("ascii", "replace") for i in range(n)]
    return dict(zip(names, zip(offs, szs)))


def find_eff(name):
    for f in EFF_CPKS:
        p = os.path.join(GAME, f)
        if not os.path.exists(p):
            continue
        for e in cpk.list_files(p):
            if str(e["name"]) == name:
                return cpk.read_file(p, e)
    return None


def est_ids(blob):
    fl = dat_list(blob)
    return {int(k[:-4]): fl[k] for k in fl
            if k.endswith(".est") and k[:-4].isdigit()}


SLOTS = 27          # fixed record slots per emitter -- measured, never varies


def est_layout(est):
    """(emitters, table_start, data_base) for an EFF\\0 blob.

    Established rather than assumed. The record table does not start at a fixed
    offset: `table_start = 32 + 16 * ceil(emitters / 4)`, which holds for every
    `.est` in all five containers (0 failures). Each record is 16 bytes laid out
    `u32, char[4] tag, u32 size, u32 offset` -- note the tag is at +4, not +0,
    which is the framing that makes the arithmetic close exactly.

    Each emitter carries the SAME 27 slots in the SAME order (see SLOT_ORDER),
    unused ones at size 0, and the used blocks are contiguous from 0. For a
    single-emitter effect `data_base + max(offset + size) == len(est)` exactly,
    which is the check that the whole framing is right rather than merely
    self-consistent.

    Multi-emitter effects do NOT satisfy that with one shared data region --
    each emitter appears to address its own -- and that is not solved here.
    """
    if est[:4] != b"EFF\0":
        return None
    n, = struct.unpack_from("<I", est, 4)
    ts = 32 + 16 * ((n + 3) // 4)
    return n, ts, ts + 16 * SLOTS * n


def est_records(est, emitter=0):
    """-> {count, records:[{tag, size, offset}]} for one emitter."""
    lay = est_layout(est)
    if lay is None:
        return None
    n, ts, _ = lay
    out = []
    for i in range(SLOTS):
        p = ts + 16 * (emitter * SLOTS + i)
        if p + 16 > len(est):
            break
        tag = est[p + 4:p + 8]
        size, off = struct.unpack_from("<2I", est, p + 8)
        out.append({"tag": tag.decode("ascii", "replace").strip(),
                    "size": size, "offset": off})
    return {"count": n, "records": out}


# The 27 slots, in file order. MJCM genuinely appears twice (slots 20 and 25).
SLOT_ORDER = ["PART", "MOVE", "EMIF", "TEX", "SZSA", "PSSA", "RTSA", "FVWK",
              "FWK", "EMMV", "EMSA", "EMPA", "EMRA", "EMFV", "EMFW", "TSC",
              "TSM", "TSN", "REND", "MJSG", "MJCM", "MJNM", "MJMM", "MJDT",
              "MJFN", "MJCM", "MJVA"]


def motion_effects():
    fx = json.load(open(MOTION_FX))
    per = collections.defaultdict(set)
    rows = 0
    for clip, rec in fx.items():
        for x in rec.get("effects", []):
            per[int(x["EffDataId"])].add(int(x["EffNo"]))
            rows += 1
    return per, rows


def cmd_map(a):
    per, rows = motion_effects()
    out = {"_": "motion_fx effect -> container. EffNo IS the .est id; "
                "EffDataId picks the .eff. See the module docstring for what "
                "is established and what is not.",
           "effect_firings": rows, "data_ids": {}}
    for did in sorted(per):
        name = container_for(did)
        rec = {"hex": "0x%X" % did, "distinct_effno": len(per[did]),
               "container": name, "effno_present_in_container": None}
        if name:
            blob = find_eff(name)
            if blob is not None:
                ids = set(est_ids(blob))
                rec["container_est_count"] = len(ids)
                rec["effno_present_in_container"] = "%d/%d" % (
                    len(per[did] & ids), len(per[did]))
                rec["missing"] = sorted(per[did] - ids)
        out["data_ids"][str(did)] = rec
    print(json.dumps(out, indent=1))
    if a.json:
        p = a.json if os.path.isabs(a.json) else os.path.join(MAP_JSON_DIR, a.json)
        open(p, "w").write(json.dumps(out, indent=1))
        print("\nwrote %s" % p)
    return 0


def cmd_ls(a):
    blob = find_eff(a.eff)
    if blob is None:
        print("%s not found in %s" % (a.eff, ", ".join(EFF_CPKS)))
        return 1
    ids = est_ids(blob)
    print("%s -- %d .est, ids %d..%d" % (a.eff, len(ids), min(ids), max(ids)))
    print(", ".join(str(i) for i in sorted(ids)))
    return 0


def cmd_show(a):
    blob = find_eff(a.eff)
    if blob is None:
        print("%s not found" % a.eff)
        return 1
    ids = est_ids(blob)
    if a.effno not in ids:
        print("EffNo %d is not an est id in %s" % (a.effno, a.eff))
        return 1
    off, size = ids[a.effno]
    r = est_records(blob[off:off + size])
    print("%s / %03d.est  %d bytes  count=%d" % (a.eff, a.effno, size, r["count"]))
    for x in r["records"]:
        print("   %-5s size %6d  offset %6d" % (x["tag"], x["size"], x["offset"]))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("map")
    p.add_argument("--json", default=None)
    p.set_defaults(fn=cmd_map)
    p = sub.add_parser("ls")
    p.add_argument("eff")
    p.set_defaults(fn=cmd_ls)
    p = sub.add_parser("show")
    p.add_argument("eff")
    p.add_argument("effno", type=int)
    p.set_defaults(fn=cmd_show)
    a = ap.parse_args()
    return a.fn(a)


if __name__ == "__main__":
    raise SystemExit(main())
