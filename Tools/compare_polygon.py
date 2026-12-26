"""Compare polygon commands and modeled pixels. No editor or host oracle.

v1's undocumented alpha_mix is modeled as normal source-over and its dst
as a drawtarget alias for the optional repeat pass. Keep raw
blend differences and a control group using the unmodified v2 defaults.
Use only with trusted local Lua scripts.
"""

import argparse
import csv
from functools import lru_cache
from pathlib import Path

import numpy as np
from compare_exedit import (
    EXTRA,
    HOST,
    SAMPLES,
    SCRIPT,
    LuaJITVM,
    decode,
    draw_state,
    find_luajit_dll,
    function,
    normalize,
    pairs,
)

CASES = [
    "",
    *EXTRA["多角形"],
    "obj.track0=3;obj.track1=2;pos={-28,-10,28,10}",
    "obj.track0=5;obj.track1=4;obj.track2=91;obj.track3=-34;fill=1",
    "obj.track0=3;obj.track1=5;pos={-40,-10,23,-15,10,-3,30,24,-19,21};fill=1",
    "obj.track0=11;obj.track1=4;pos={-24,-18,0,26,0,26,32,-27}",
    "obj.track0=2;obj.track1=16;obj.track2=112;obj.track3=72;fill=1;r_num=5",
    "obj.track0=7;obj.track1=6;obj.track2=51;obj.track3=100",
]


@lru_cache(maxsize=512)
def coverage(circle, coords):
    # Rasterize each convex command on its own 8x8 grid, including round caps.
    vertices = np.array(coords).reshape(4, 3)[:, :2]
    x0, y0 = np.floor(vertices.min(axis=0)).astype(int)
    x1, y1 = np.ceil(vertices.max(axis=0)).astype(int)
    x = (np.arange((x1 - x0) * 8) + 0.5) / 8 + x0
    y = ((np.arange((y1 - y0) * 8) + 0.5) / 8 + y0)[:, None]
    if circle:
        cx, cy = vertices.mean(axis=0)
        mask = (x - cx) ** 2 + (y - cy) ** 2 <= (vertices[1, 0] - cx) ** 2
    else:
        mask = np.zeros((len(y), len(x)), bool)
        # Half-open ray crossing handles a triangle's repeated final vertex.
        ax, ay = vertices[-1]
        for bx, by in vertices:
            if by != ay:
                mask ^= ((ay > y) != (by > y)) & (x < ax + (bx - ax) * (y - ay) / (by - ay))
            ax, ay = bx, by
    return x0, y0, mask.reshape(y1 - y0, 8, x1 - x0, 8).mean(axis=(1, 3))


def rotate(src, w, h, angle):
    c, s = np.cos(np.radians(angle)), np.sin(np.radians(angle))
    y, x = np.mgrid[:h, :w] + 0.5
    x -= w / 2
    y -= h / 2
    u = (x * c + y * s) + src.shape[1] / 2 - 0.5
    v = (y * c - x * s) + src.shape[0] / 2 - 0.5
    a, b = np.floor(u).astype(int), np.floor(v).astype(int)
    result = np.zeros_like(u)
    for i, fx in enumerate([1 - (u - a), u - a]):
        for j, fy in enumerate([1 - (v - b), v - b]):
            ok = (a + i >= 0) & (a + i < src.shape[1]) & (b + j >= 0) & (b + j < src.shape[0])
            result[ok] += fx[ok] * fy[ok] * src[b[ok] + j, a[ok] + i]
    return result


@lru_cache(maxsize=4)
def render(commands):
    mode = "none"
    for line in commands:
        cmd, *args = line.split(":")
        if cmd == "setoption" and args[0] in ("drawtarget", "dst") and args[1] == "tempbuffer":
            w, h = map(int, args[2:])
            target = np.zeros((h, w))
        elif cmd == "load" and args[0] == "tempbuffer":
            source = target
        elif cmd == "load" and args[0] == "figure":
            circle = args[1] == "円"
            rgb = int(args[2])
        elif cmd == "setoption" and args[0] == "blend":
            mode = args[1]
        elif cmd in ("drawpoly", "draw"):
            if cmd == "drawpoly":
                x, y, s = coverage(circle, tuple(map(float, args[:12])))
                x += w // 2
                y += h // 2
                dst = target[y : y + s.shape[0], x : x + s.shape[1]]
            else:
                assert args[:7] == ["0", "0", "0", "1", "1", "0", "0"]
                s = rotate(source, w, h, float(args[-1]))
                dst = target
            if mode == "alpha_add":
                np.minimum(1, dst + s, out=dst)
            elif mode == "alpha_max":
                np.maximum(dst, s, out=dst)
            elif mode in ("alpha_mix", "none"):
                dst[:] = s + dst * (1 - s)
            else:
                raise ValueError(mode)
    # One constant ink, placed at 85% opacity on a translucent background.
    a = source[..., None] * 0.85
    ink = np.array([rgb >> 16, (rgb >> 8) & 255, rgb & 255, 255]) / 255
    out = a * ink + (1 - a) * np.array([0.125, 0.0625, 0.1875, 0.25])
    return np.rint(out * 255).astype(np.int16)


def main(vm, old, output):
    def run(program):
        ok, result = vm.run(program, "polygon")
        if not ok:
            raise ValueError(result)
        return result

    for module, path in (("mathlib", old / "mathlib.lua"), ("aul2box", SCRIPT / "aul2box.lua")):
        run(f"package.loaded.{module}=(function()\n{decode(path)}\nend)()\nreturn 'ready'")
    run(HOST)
    _, _, before, after = next(x for x in pairs(old) if x[1] == "多角形")
    total = errors = control = 0
    with output.open("x", encoding="utf-8-sig", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(
            [
                "variant",
                "frame",
                "profile",
                "edge_over",
                "raw_draw_state_equal",
                "equal_if_source_over_and_dst_alias",
                "pixels",
                "modeled_rgba8_mismatch",
                "max_delta",
                "partial_alpha_pixels",
            ]
        )
        for variant, settings in enumerate(CASES):
            for over in (0, 1):
                source = function("oldfn", before, settings) + function(
                    "newfn", after, settings + f"\nedge_over={over}"
                )
                records = run(source + SAMPLES).split(chr(31))
                assert len(records) == 14
                for record in records:
                    frame, profile, x, y = record.split(chr(30))
                    a, b = normalize(x), normalize(y)
                    raw = draw_state(a) == draw_state(b)
                    modeled = draw_state(
                        [
                            line.replace("blend:alpha_mix", "blend:none").replace(
                                "setoption:dst:", "setoption:drawtarget:"
                            )
                            for line in a
                        ]
                    ) == draw_state(b)
                    # Object-state traces vary by frame. Rasterize the actual commands.
                    old_px, new_px = [
                        render(tuple(line for line in seq if not line.startswith("state:"))) for seq in [a, b]
                    ]
                    diff = np.abs(old_px - new_px)
                    changed = int(np.count_nonzero(diff.any(axis=2)))
                    partial = int(np.count_nonzero((old_px[:, :, 3] > 64) & (old_px[:, :, 3] < 226)))
                    writer.writerow(
                        [
                            variant,
                            frame,
                            profile,
                            over,
                            int(raw),
                            int(modeled),
                            diff.size // 4,
                            changed,
                            diff.max(),
                            partial,
                        ]
                    )
                    total += over
                    errors += int(over and (changed or not modeled or not partial))
                    control += int(not over and changed > 0)
    print(f"source-over model {total - errors}/{total}, controls with visible differences {control}/{total}")
    return int(errors != 0 or control == 0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("old", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    vm = LuaJITVM(find_luajit_dll(None))
    try:
        raise SystemExit(main(vm, args.old, args.output))
    finally:
        vm.close()
