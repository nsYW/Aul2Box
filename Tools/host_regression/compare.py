"""Compare two complete SDK exports. Differences fail unless explicitly requested for diagnostics."""
import argparse
import csv
from hashlib import sha256
import json
import math
from pathlib import Path

import numpy as np


def inspect(folder):
    meta = {}
    for line in (folder / "events.txt").read_text(encoding="ascii").splitlines():
        field, value = line.split()
        meta[field] = int(value)
    required = dict(edit_ready=1, video_frames=600, width=1920, height=1080, rate=60, scale=1,
                    audio_rate=48000, channels=2, samples=480000, complete=600, closed_output=1)
    for key, value in required.items():
        if meta.get(key) != value:
            raise ValueError(f"{folder} invalid {key}")
    if (folder / "frames.bgr").stat().st_size != 600*1920*1080*3:
        raise ValueError(f"{folder} incomplete frames")
    pcm = (folder / "audio.pcm").read_bytes()
    if len(pcm) != 480000*2*2:
        raise ValueError(f"{folder} incomplete PCM")
    errors = [line for p in sorted(folder.glob("*.log"))
              for line in p.read_text(encoding="utf8", errors="replace").splitlines()
              if "[ERROR]" in line]
    return dict(project=sha256((folder / "project.aup2").read_bytes()).hexdigest(),
                audio=sha256(pcm).hexdigest(), silent=not any(pcm), errors=errors)


def compare(before, after, report, allow_input_change=False, allow_host_errors=False):
    a, b = inspect(before), inspect(after)
    if a["project"] != b["project"] and not allow_input_change:
        raise ValueError("Input projects differ")
    size = 1920*1080*3
    black = sha256(bytes(size)).hexdigest()
    total = peak = changed = pixels = 0
    unique = set()
    report.parent.mkdir(parents=True, exist_ok=True)
    with (before / "frames.bgr").open("rb") as src, (after / "frames.bgr").open("rb") as dst, \
            report.with_suffix(".csv").open("w", encoding="ascii", newline="") as csv_file:
        rows = csv.writer(csv_file)
        rows.writerow(["frame", "before_sha256", "after_sha256", "different_pixels", "max_abs", "rmse"])
        for frame in range(600):
            x, y = src.read(size), dst.read(size)
            if len(x) != size or len(y) != size:
                raise IOError("Short video read")
            hx = sha256(x).hexdigest()
            count = largest = squared = 0
            hy = hx
            if x != y:
                hy = sha256(y).hexdigest()
                delta = np.subtract(np.frombuffer(x, np.uint8), np.frombuffer(y, np.uint8), dtype=np.int16)
                different = np.bitwise_or.reduce(delta.reshape(-1, 3), axis=1)
                count = int(np.count_nonzero(different))
                largest = int(np.abs(delta).max())
                squared = int(np.square(delta, dtype=np.int32).sum(dtype=np.int64))
                total += squared
                peak = max(peak, largest)
                pixels += count
                changed += 1
            unique.add(hy)
            rows.writerow([frame, hx, hy, count, largest, math.sqrt(squared/size)])
    audio_equal = a["audio"] == b["audio"]
    result = dict(before=a, after=b, frames=600, different_frames=changed, different_pixels=pixels,
                  max_abs=peak, rmse=math.sqrt(total/(600*size)), audio_equal=audio_equal,
                  distinct_frames=len(unique), black_only=unique == {black})
    report.with_suffix(".json").write_text(json.dumps(result, indent=2, ensure_ascii=False)+"\n", encoding="utf8")
    print(report.name, {k: v for k, v in result.items() if k not in ("before", "after")}, flush=True)
    if (a["errors"] or b["errors"]) and not allow_host_errors:
        raise ValueError("Host errors in logs")
    if result["black_only"]:
        raise ValueError("Entire export is black")
    return not changed and audio_equal


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("before", "after", "report"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--allow-host-errors", action="store_true")
    parser.add_argument("--allow-input-change", action="store_true")
    parser.add_argument("--measure-only", action="store_true")
    args = parser.parse_args()
    same = compare(args.before, args.after, args.report, args.allow_input_change, args.allow_host_errors)
    if not same and not args.measure_only:
        raise SystemExit("Export mismatch")
