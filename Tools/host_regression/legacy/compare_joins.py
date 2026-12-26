"""Compare pixels within a stroke radius plus two pixels of any vertex."""

import json
import math
import sys

import numpy as np
from compare_polygon import check, frames
from host1 import here, target
from polygon import cases


def join_mask(case):
    n = case["n"]
    radius = case["rad"] * 0.5
    if radius:
        phase = math.pi / 4 if n == 4 else 0
        angles = np.arange(n) * (2 * math.pi / n) + phase
        points = np.column_stack((np.sin(angles), -np.cos(angles))) * radius
    else:
        points = np.asarray(case["pts"], dtype=float).reshape(n, 2)
    ratio = case["aspect"] * 0.01
    points *= [1 - max(0, ratio), 1 + min(0, ratio)]
    pad = case["w"] * 0.5 + 2
    mask = np.zeros((240, 320), bool)
    for j in range(case["repeat"]):
        angle = j * 2 * math.pi / case["repeat"]
        c, s = math.cos(angle), math.sin(angle)
        for x, y in points @ [[c, s], [-s, c]]:
            # BGR files are bottom-up with pixel centers at half integers.
            col, row = x + 159.5, 119.5 - y
            left, right = max(0, math.ceil(col - pad)), min(320, math.floor(col + pad) + 1)
            top, bottom = max(0, math.ceil(row - pad)), min(240, math.floor(row + pad) + 1)
            yy, xx = np.ogrid[top:bottom, left:right]
            mask[top:bottom, left:right] |= (xx - col) ** 2 + (yy - row) ** 2 <= pad**2
    return mask


def main(old, baseline, new, report, *, corners=False):
    out = target(report)
    out.mkdir()
    totals = {
        key: {"pixels": 0, "different": 0, "above_one": 0, "sum_abs": 0, "max": 0}
        for key in ("before", "after")
    }
    for bg in (0, 1):
        ref = frames(here / f"{old}-{bg}" / "output.bgr", 240, 320)
        rendered = {}
        for key, prefix in (("before", baseline), ("after", new)):
            folder = here / f"{prefix}-{bg}"
            check(folder)
            rendered[key] = frames(folder / "frames.bgr", 1080, 1920)[:, 420:660, 1440:1760]
        for i, case in enumerate(cases(bg, corners=corners)):
            roi = join_mask(case)
            legacy = ref[i][roi].astype(np.int16)
            for key, images in rendered.items():
                diff = np.abs(legacy - images[i][roi])
                peak = diff.max(axis=1)
                r = totals[key]
                r["pixels"] += len(peak)
                r["different"] += int(np.count_nonzero(peak))
                r["above_one"] += int(np.count_nonzero(peak > 1))
                r["sum_abs"] += int(diff.sum())
                r["max"] = max(r["max"], int(peak.max()))
    for stats in totals.values():
        stats["mae"] = stats["sum_abs"] / (3 * stats["pixels"])
    (out / "joins.json").write_text(json.dumps(totals, indent=2), encoding="utf8")
    print(totals)
    for field in ("sum_abs", "above_one", "max"):
        if totals["after"][field] > totals["before"][field]:
            raise ValueError(f"join regression: {field}")


if __name__ == "__main__":
    main(*(s for s in sys.argv[1:] if s != "--corners"), corners="--corners" in sys.argv)
