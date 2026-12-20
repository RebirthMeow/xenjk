"""Check the final night garden PK3, including BC7 filtering and XDRF seams.

Run with python -I tools/levelport/check_waterfall_current.py <scene.pk3>.
"""
import argparse
from collections import Counter
import io
import json
from pathlib import Path
import zipfile

import numpy as np
from PIL import Image
from scipy.ndimage import map_coordinates


def check(path):
    with zipfile.ZipFile(path) as scene:
        if scene.testzip() is not None:
            raise ValueError("Scene failed CRC validation")
        water = scene.read("maps/rt_waterfall.xwat")
        name = water[-64:].partition(b"\0")[0].decode("ascii")
        field = np.asarray(Image.open(io.BytesIO(scene.read(name))), dtype=float)/255
        records = scene.read("maps/rt_waterfall.xdrf").decode("ascii").splitlines()
        has_bells = "maps/rt_waterfall.signals" in scene.namelist()
    if field.shape[-1] != 4 or records[0] != "xdrf 1":
        raise ValueError("Expected impact water and XDRF version 1")
    # In the southern third the field is neutral even where alpha is zero.
    # RGBA premultiplication on the way to DDS would produce (-1,-1).
    velocity = field[:, :, :2]*2-1
    if np.max(abs(velocity[:len(field)//3])) > .025:
        raise ValueError("Unexpected current on the quiet side of the bridge")
    info = {"moving": [], "koi": []}
    counts = Counter()
    keys = None
    origins = []
    chimes = 0
    for record in records[1:]:
        kind, values = record.split(" ", 1)
        numbers = np.fromstring(values, sep=" ")
        if not np.isfinite(numbers).all():
            raise ValueError("Non-finite record")
        if kind == "pond":
            x0, y0, width, water_z = numbers
            # Grid width is serialized with six significant digits.
            extent = 12*width + .001
            if not (x0 <= -370 and y0 <= -290 and x0+extent >= 370 and
                    y0+extent >= 470 and water_z == -8):
                raise ValueError("Wake grid does not cover the pond")
        elif kind == "course":
            period, n = numbers[:2]
            keys = numbers[2:].reshape(int(n), 6)
            if not (1 <= period <= 600 and 4 <= n <= 4096):
                raise ValueError("Bad course")
            yaw = np.unwrap(np.r_[keys[:, 3], keys[0, 3]])
            if abs(np.diff(yaw)).max() > .6:
                raise ValueError("Abrupt turn, including the loop seam")
        elif kind == "ride":
            if keys is None:
                raise ValueError("Missing course")
            x, y, z, part, *_ = numbers
            origins.append([x, y, z])
            if part == 5 and z > 20 and has_bells:
                # Suspended objects use the same passive transform as lilies.
                # check_waterfall_sound verifies their hinges and contact keys.
                chimes += 1
                continue
            index = counts[part]
            counts[part] += 1
            if part == 5:
                if np.linalg.norm(keys[:, :2], axis=1).max() > 1:
                    raise ValueError("Unmoored lily")
                continue
            if part not in (0, 1, 6):
                continue

            # Test between every pair of keys, including last to first.
            pos = keys[:, :2] + [x, y]
            delta = np.roll(pos, -1, axis=0)-pos
            speed = np.linalg.norm(delta, axis=1)*n/period
            mid = pos+delta*.5
            # Pond mesh UVs map [-370,370] x [-290,470] to [0,1]^2.
            uv = (mid + [370, 290]) / [740, 760]
            coords = (uv[:, ::-1]*velocity.shape[:2]-.5).T
            flow = np.stack([map_coordinates(c, coords, order=1)
                             for c in velocity.transpose(2, 0, 1)], axis=1)
            active = np.linalg.norm(flow, axis=1) > .06
            if not active.any():
                continue
            upstream = np.sum(flow*delta, axis=1) < 0
            against = int(np.count_nonzero(active & upstream))
            if part != 1 and against:
                raise ValueError(f"Passive object {part}/{index} fights the current")
            info["koi" if part == 1 else "moving"].append({
                "kind": {0: "lantern", 1: "koi", 6: "leaf"}[part], "index": index,
                "period_s": period, "min_speed": round(float(speed.min()), 3),
                "max_speed": round(float(speed.max()), 3),
                "flow_samples": int(active.sum()), "upstream_samples": against})
        else:
            raise ValueError(f"Unknown current record {kind}")
    if chimes != (4 if has_bells else 0):
        raise ValueError("Expected a striker and paper sail on each bell")
    if counts != {0: 9, 1: 12, 2: 12, 3: 12, 4: 12, 5: 78, 6: 24}:
        raise ValueError(f"Unexpected night garden instances {counts}")
    if Counter(obj["kind"] for obj in info["moving"]) != {"lantern": 2, "leaf": 8}:
        raise ValueError("Missing moving-water courses")
    if sum(obj["upstream_samples"] > 0 for obj in info["koi"]) < 2:
        raise ValueError("Koi never swim upstream")
    origins = np.array(origins)
    near = (np.abs(origins[:, None]-origins) < .04).all(axis=2)
    if near.sum() != len(origins):
        raise ValueError("Ambiguous ride pivots")
    info["rides"] = len(origins)
    return info


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scene", type=Path)
    print(json.dumps(check(parser.parse_args().scene), indent=2))
