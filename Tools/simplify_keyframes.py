"""Thin shared, linear AviUtl2 keyframes into a separate editable project.

Only recognized transform and contour tracks are eligible. Unknown vectors,
scripted easing, duplicate times, implicit channels and static objects are left
alone. Tolerances bound channel values, not the rendered pixel error.
"""
from __future__ import annotations

import argparse
from math import isfinite
from pathlib import Path
import re


LINEAR = ",直線移動,0"
OBJECT = re.compile(r"(?m)(?=^\[\d+\]\r?$)")
# Per-axis pixels, degrees, percentages or phase (turns), respectively.
TOLERANCES = {
    "標準描画": {"X": .15, "Y": .15, "Z": .15, "中心X": .15, "中心Y": .15,
             "X軸回転": .02, "Y軸回転": .02, "Z軸回転": .02, "拡大率": .01,
             "縦横比": .01, "透明度": .01},
    "頂点パッチ@Aul2Box_Contour": {p + a: .15 for p in "ABCD" for a in "XY"},
    "曲面投影@Aul2Box_Projection": {"水平位相": .000001, "垂直位相": .000001,
                                "波の位相": .000001, "方位角": .01, "ねじれ": .01},
    "濃度順描画@Aul2Box_Projection": {"進行度%": .001},
    "輪郭モーフ@Aul2Box_Contour": {"進行度%": .001},
}


def keep_keys(times, channels):
    """Split at the worst normalized error over all channels of this object."""
    # Don't change the last interval. The host treats the end frame specially.
    last = len(times) - 1
    keep = {0, last - 1, last}
    work = [(0, last - 1)]
    while work:
        left, right = work.pop()
        width = times[right] - times[left]
        peak, pivot = 1., None
        for i in range(left + 1, right):
            t = (times[i] - times[left]) / width
            for values, tol in channels:
                delta = values[i] - (values[left] + t * (values[right] - values[left]))
                if abs(delta) > peak * tol:
                    peak, pivot = abs(delta) / tol, i
        if pivot is not None:
            keep.add(pivot)
            work.extend(((left, pivot), (pivot, right)))
    return sorted(keep)


def reduce_object(block, scale):
    frames = list(re.finditer(r"(?m)^frame=([0-9,]+)\r?$", block))
    if len(frames) != 1:
        return block, 0, 0
    raw = frames[0][1].split(",")
    if any(not x.isdecimal() for x in raw):
        return block, 0, 0
    times = list(map(int, raw))
    total = max(0, len(times) - 2)
    if total < 2 or any(b <= a for a, b in zip(times, times[1:])):
        return block, total, 0
    effect = ""
    tracks, entries = [], [(frames[0].span(1), raw)]
    for m in re.finditer(r"(?m)^([^=\r\n]+)=([^\r\n]*)", block):
        key, val = m.groups()
        if key == "effect.name":
            effect = val
        if m.start() == frames[0].start() or "," not in val:
            continue
        tol = TOLERANCES.get(effect, {}).get(key)
        if not tol or not val.endswith(LINEAR):
            return block, total, 0
        cells = val[:-len(LINEAR)].split(",")
        if len(cells) != len(times):
            return block, total, 0
        try:
            values = list(map(float, cells))
        except ValueError:
            return block, total, 0
        if any(not isfinite(x) or abs(x) > 1e12 for x in values):
            return block, total, 0
        tracks.append((values, tol * scale))
        entries.append(((m.start(2), m.end(2) - len(LINEAR)), cells))
    if not tracks:
        return block, total, 0
    kept = keep_keys(times, tracks)
    for (a, b), cells in reversed(entries):
        block = block[:a] + ",".join(cells[i] for i in kept) + block[b:]
    return block, total, len(times) - len(kept)


def simplify(text, scale=1.0):
    if not isfinite(scale) or not 0 < scale <= 10:
        raise ValueError("Expected a positive tolerance multiplier no greater than 10")
    chunks = OBJECT.split(text)
    total = changed = removed = 0
    for index in range(1, len(chunks)):
        chunks[index], count, n = reduce_object(chunks[index], scale)
        total += count
        removed += n
        changed += bool(n)
    return "".join(chunks), dict(objects=len(chunks)-1, changed=changed,
                                 before=total, removed=removed, after=total-removed)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("project", type=Path)
    ap.add_argument("output", type=Path, nargs="?", help="New file. Omit to print statistics only.")
    ap.add_argument("--scale", type=float, default=1., help="Tolerance multiplier (0, 10]")
    args = ap.parse_args()
    text, counts = simplify(args.project.read_bytes().decode("utf8"), args.scale)
    if args.output:
        if args.output.suffix.lower() != ".aup2":
            ap.error("Output must be an .aup2 file")
        with args.output.open("xb") as f:
            f.write(text.encode("utf8"))
    print(counts)


if __name__ == "__main__":
    main()
