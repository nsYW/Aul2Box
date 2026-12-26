"""Compare CPU filters using legacy x86 and current x64 module runners, without starting an editor."""

import argparse
import csv
import hashlib
import subprocess
import tempfile
from collections import Counter
from pathlib import Path

import numpy as np


def cases():
    for radius in (0, 1, 3, 5, 18):
        yield 665, f"medianblur {radius}", f"classic_filter 0 {radius} 0 0 0 0 0 true"
    for w, h in [(1, 1), (2, 2), (4, 5), (10, 10), (23, 17), (300, 300)]:
        for mode in (0, 1):
            yield 666, f"boxfilter {w} {h} {mode}", f"classic_filter 5 {w} {h} {mode}"
    for a, b, sx, sy in [(1, 1, 0, 0), (2, 2, 0, 0), (3, 3, 0, 0), (4, 4, 0, 0), (7, 6, 2, 3)]:
        yield 667, f"gaussianfilter {a} {b} {sx} {sy}", f"classic_filter 6 {a} {b} {sx} {sy}"
    for d, r, s in [(10, 100, 5), (0, 30, 3), (11, 157, 12), (1, 1, 1), (30, 300, 30)]:
        yield 668, f"bilateralfilter {d} {r} {s}", f"classic_filter 10 {d} {r} {s}"
    for rgb in ("false", "true"):
        for size in (1, 2, 3, 4):
            for gain, bias in ((100, 0), (50, 15), (137, -27)):
                for x, y in ((1, 0), (0, 1), (1, 1)):
                    yield (
                        671,
                        f"sobel {size} {gain} {bias} {rgb} {x} {y}",
                        (
                            f"classic_filter 1 {size} {rgb} {str(bool(x)).lower()} {str(bool(y)).lower()} {gain / 100} {bias} true"
                        ),
                    )
                yield (
                    672,
                    f"laplacian {size} {gain} {bias} {rgb}",
                    (f"classic_filter 2 {size} {rgb} true true {gain / 100} {bias} true"),
                )
        for size in (1, 2, 3):
            for low, high in ((60, 180), (100, 500)):
                yield (
                    673,
                    f"cannyfilter {low} {high} {size} {rgb}",
                    f"classic_filter 4 {size} {rgb} {low} {high}",
                )
    for shape in range(3):
        for r, it in ((1, 1), (2, 1), (3, 2), (5, 3)):
            for m in range(2):
                yield (
                    674,
                    f"dilateerode {r} {it} {shape} {m}",
                    f"morph_2d {r} {r} {1 - m} {shape} {it} empty true",
                )
            for m in range(1, 6):
                yield (
                    676,
                    f"morphology {r} {it} {shape} {m}",
                    f"morph_2d {r} {r} {m + 1} {shape} {it} empty true",
                )
        for r, g, b in ((-2, 1, 3), (5, -3, 0), (0, 0, 0)):
            yield (
                675,
                f"dilateerodergb {shape} {r} {g} {b} 1 1 1",
                f"morph_2d 0 0 0 {shape} 1 rgb {r} {g} {b} true",
            )
    for bits in range(8):
        flags = f"{bits & 1} {(bits >> 1) & 1} {(bits >> 2) & 1}"
        yield 675, f"dilateerodergb 0 -2 1 3 {flags}", "morph_2d 0 0 0 0 1 rgb -2 1 3 true"
    for k, lo, hi in [
        (1, 0, 255),
        (2, 0, 255),
        (5, 0, 255),
        (8, 0, 255),
        (2, 55, 170),
        (3, 0, 50),
        (6, 170, 55),
        (2, 64, 64),
    ]:
        yield 677, f"kmeansdecolor {k} {hi} {lo}", f"classic_filter 9 {k} {lo} {hi}"
    for mode in range(5):
        for otsu in ("false", "true"):
            yield 678, f"threshold {mode} {otsu} 119", f"classic_filter 7 {mode} {otsu} 119"
    for mean in (0, 1):
        for inv in (0, 1):
            for r, bias in ((1, 0), (4, 3), (12, 10)):
                yield (
                    679,
                    f"adaptivethreshold {bias} {r} {mean} {inv}",
                    f"classic_filter 8 {r} {mean} {inv} {bias}",
                )
    for r, c, level in ((1, 12, 1), (10, 10, 1), (3, 30, 2), (20, 50, 5)):
        yield 684, f"meanshiftfilter {r} {c} {level}", f"classic_filter 3 {r} {c} {level} 0 0 0 true"


def fixtures():
    yield "noise", np.random.default_rng(9).integers(0, 256, (32, 32, 4), dtype=np.uint8)
    y, x = np.mgrid[:33, :47]
    a = np.clip(128 + 32 * (x - y), 0, 255)
    yield "edge", np.stack([x * 5, y * 7, (x > 23) * 255, a], axis=-1).astype(np.uint8)
    yield "flat", np.full((31, 41, 4), [31, 73, 231, 128], dtype=np.uint8)
    v = np.zeros((37, 43, 4), dtype=np.uint8)
    v[2:33, 5:40] = [230, 125, 7, 255]
    v[::4, ::6] = [0, 255, 127, 63]
    yield "grid", v


def run(args, work):
    inputs = []
    commands = [[], []]
    position = 0
    frames = list(fixtures())
    if args.sequence:
        frames = [(f"frame{i}", np.roll(frames[i % 4][1], i // 4, axis=1)) for i in range(args.sequence)]
    if args.sweep:
        rng = np.random.default_rng(93)
        frames = []
        for i in range(args.sweep):
            h, w = rng.integers(9, 84, size=2)
            image = rng.integers(0, 256, (h, w, 4), dtype="u1")
            if i % 3 == 1:
                image[:, :, :3] = image[:, :, :3] // 3 + 77
            elif i % 3 == 2:
                image[:, :, :3] &= 0xC0
            frames.append((f"mix{i}", image))
    for label, im in frames:
        h, w = im.shape[:2]
        im.tofile(work / (label + ".rgba"))
        jobs = (
            cases()
            if not args.sequence
            else [(677, f"kmeansdecolor {args.colors} 255 0", f"classic_filter 9 {args.colors} 0 255")]
        )
        if args.sweep:
            colors = int(rng.integers(1, 33))
            lo, hi = map(int, rng.integers(0, 256, size=2))
            jobs = [(677, f"kmeansdecolor {colors} {hi} {lo}", f"classic_filter 9 {colors} {lo} {hi}")]
        for number, old, new in jobs:
            if args.only and number not in args.only:
                continue
            if number == 677 and args.shared_rng:
                new += f" {position}.0"
                position += 1 + 6 * (int(old.split()[1]) - 1)
            i = len(inputs)
            inputs.append((label, number, old, new, w, h))
            for k, cmd in enumerate((old, new)):
                commands[k].append(f"{label}.rgba {k}_{i}.rgba {w} {h} {cmd}")
    if not inputs:
        raise ValueError("No test cases")
    if args.seek:
        # Keep the reference chronological. Submit v2 frames in a different order.
        np.random.default_rng(116).shuffle(commands[1])
    for exe, lines in zip(
        (
            [args.reference, args.legacy / "lua51.dll", args.legacy / "ocv_module.dll"],
            [args.test, args.module, "--classic-probe"],
        ),
        commands,
    ):
        # The v1 DLL shares its random state across calls. Isolate each
        # clustering job for a reproducible first-frame comparison.
        if exe[0] == args.reference and not args.shared_rng:
            for line in lines:
                if " kmeansdecolor " in line:
                    subprocess.run(
                        exe,
                        input=line + "\n",
                        cwd=work,
                        text=True,
                        capture_output=True,
                        timeout=30,
                        check=True,
                    )
            lines = [s for s in lines if " kmeansdecolor " not in s]
        if not lines:
            continue
        proc = subprocess.run(
            check=False,
            args=exe,
            input="\n".join(lines) + "\n",
            cwd=work,
            text=True,
            capture_output=True,
            timeout=180,
        )
        if proc.returncode:
            raise RuntimeError(
                f"{exe[0]} returned {proc.returncode} {proc.stdout[-300:]} {proc.stderr[-300:]}"
            )
    count = Counter()
    with args.output.open("x", encoding="utf-8-sig", newline="") as log:
        wtr = csv.writer(log)
        wtr.writerow(
            [
                "id",
                "input",
                "old",
                "new",
                "pixels",
                "different",
                "diff_rgb",
                "diff_alpha",
                "max_rgb",
                "max_alpha",
                "old_sha256",
                "new_sha256",
            ]
        )
        for i, (label, n, old, new, w, h) in enumerate(inputs):
            raw = [(work / f"{k}_{i}.rgba").read_bytes() for k in range(2)]
            a, b = (np.frombuffer(x, np.uint8).reshape(w * h, 4).astype(np.int16) for x in raw)
            d = np.abs(a - b)
            mismatch = np.count_nonzero(d.any(1))
            count[n, "pass" if not mismatch else "differ"] += 1
            wtr.writerow(
                [
                    n,
                    label,
                    old,
                    new,
                    w * h,
                    mismatch,
                    np.count_nonzero(d[:, :3].any(1)),
                    np.count_nonzero(d[:, 3]),
                    d[:, :3].max(),
                    d[:, 3].max(),
                    *(hashlib.sha256(x).hexdigest() for x in raw),
                ]
            )
    print(
        " / ".join(
            f"{n}: {count[n, 'pass']} exact, {count[n, 'differ']} different"
            for n in sorted({k[0] for k in count})
        )
    )
    return sum(v for (n, status), v in count.items() if status == "differ")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for param in ["legacy", "reference", "test", "module", "output"]:
        parser.add_argument(param, type=lambda s: Path(s).resolve())
    parser.add_argument("--only", type=int, nargs="+")
    parser.add_argument(
        "--shared-rng", action="store_true", help="Keep v1 clustering RNG state between frames"
    )
    parser.add_argument("--sequence", type=int, default=0, help="Run a fixed-K clustering clip")
    parser.add_argument("--colors", type=int, default=5)
    parser.add_argument("--sweep", type=int, default=0, help="Variable image sizes, colors and bounds")
    parser.add_argument("--seek", action="store_true", help="Shuffle only the new module calls")
    parser.add_argument("--strict", action="store_true")
    args = parser.parse_args()
    if not 1 <= args.colors <= 32 or not 0 <= args.sequence <= 4096:
        parser.error("expected 1..32 colors and 0..4096 frames")
    if not 0 <= args.sweep <= 1024 or (args.sweep and args.sequence):
        parser.error("use --sweep 1..1024 or --sequence, not both")
    if args.sequence or args.sweep:
        args.shared_rng = True
    with tempfile.TemporaryDirectory() as tmp:
        errors = run(args, Path(tmp))
    raise SystemExit(int(args.strict and errors > 0))
