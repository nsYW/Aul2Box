"""Paired native and auto-output exports of AviUtl2's single-draw stock motions."""
import argparse
import json
import shutil
import tempfile
from pathlib import Path

import numpy as np

from layer_cases import example, native_control
from standard_output import capture, check_profile

MOTIONS = (
    "震える 振り子 弾む 座標の拡大縮小(個別オブジェクト) ランダム方向から登場 拡大縮小して登場 "
    "ランダム間隔で落ちながら登場 弾んで登場 広がって登場 起き上がって登場 何処からともなく登場 "
    "反復移動 座標の回転(個別オブジェクト) 点滅 点滅して登場 揺らぎ"
).split()
SPAN = 6


def make_project():
    head, circle = example("Builtin-Group").split("[1]\n", 1)
    parts = [head.replace("0,179", f"0,{len(MOTIONS) * SPAN - 1}")]
    for index, name in enumerate(MOTIONS):
        start = index * SPAN
        body = circle.replace("0,179", f"{start},{start + SPAN - 1}")
        body = body.replace("[1.1]", f"[1.1]\neffect.name={name}\n[1.2]")
        parts.append(f"[{index+1}]\n" + body.replace("[1.", f"[{index+1}.").rstrip() + "\n")
    return "".join(parts)


def sampling_project():
    # Just below and above the measured 1.05 texel boundary. Also check
    # reflection around 90 degrees and perspective at shallow incidence.
    poses = {
        "Z軸回転": [-3, -2, 0.1, 1, 2, 2.5, 2.9, 2.94, 2.95, 3, 8, 28, 45, 87, 88, 89, 90, 91, 180],
        "拡大率": [40, 65, 85, 93, 94, 95, 95.2, 95.3, 96, 98, 99, 99.9, 100, 101, 110, 150],
        "X軸回転": [1, 2, 3, 5, 10, 15, 30, 45, 60, 70, 85],
    }
    settings = [(axis, value) for axis, values in poses.items() for value in values]
    head, circle = example("Builtin-Group").split("[1]\n", 1)
    parts = [head.replace("0,179", f"0,{len(settings)-1}")]
    for index, (axis, value) in enumerate(settings):
        field = "拡大率=100.00" if axis == "拡大率" else "Z軸回転=0.00"
        body = circle.replace("0,179", f"{index},{index}").replace(field, f"{axis}={value}")
        parts.append(f"[{index+1}]\n" + body.replace("[1.", f"[{index+1}.").rstrip() + "\n")
    return "".join(parts), [f"{axis}={value}" for axis, value in settings]


def verify(folder, sampling=False):
    check_profile(folder)
    if sampling:
        project, labels = sampling_project()
        span = 1
    else:
        project, labels, span = make_project(), MOTIONS, SPAN
    frames = span * len(labels)
    if shutil.disk_usage(folder).free < 2 * frames * 640 * 360 * 3 + 128 * 1024**2:
        raise OSError("Insufficient space for paired motion captures")
    effects = [] if sampling else [(name, "") for name in MOTIONS]
    cases = {name: dict(peak=0, changed=0, error=0) for name in labels}
    with tempfile.TemporaryFile(dir=folder) as reference:
        capture(folder, native_control(project, frames, False), frames, 0,
                inspect_frame=lambda i, b: reference.write(b), expected_filters=effects)
        reference.seek(0)

        def measure(index, block):
            ref = reference.read(len(block))
            delta = np.abs(np.subtract(np.frombuffer(block, "u1"), np.frombuffer(ref, "u1"), dtype=np.int16))
            row = cases[labels[index // span]]
            row["peak"] = max(row["peak"], int(delta.max()))
            row["changed"] += int(np.count_nonzero(delta.reshape(-1, 3).any(axis=1)))
            row["error"] += int(delta.sum())

        _, stats = capture(folder, project, frames, frames * 2, inspect_frame=measure, expected_filters=effects)
    peak = max(row["peak"] for row in cases.values())
    changed = sum(row["changed"] for row in cases.values())
    mean = sum(row["error"] for row in cases.values()) / (frames * 640 * 360 * 3)
    kind = "sampling" if sampling else "stock-motion"
    print(json.dumps(dict(case=kind, **stats, max_channel_delta=peak, changed_pixels=changed,
                          mean_channel_delta=mean, per_case=cases), ensure_ascii=False), flush=True)
    if sampling and any(r["peak"] > 1 for key, r in cases.items() if not key.startswith("X軸")):
        raise RuntimeError("Flat sampling differs by more than one code value")
    if not sampling and cases["震える"]["peak"] > 1:
        raise RuntimeError("Unexpected blur on a small rotation")
    if peak > 40 or mean > 0.005:
        raise RuntimeError(f"Stock motion regression, peak {peak}, mean {mean:.6f}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--profile", type=Path, required=True)
    parser.add_argument("--sampling", action="store_true", help="Check rotation and scale boundaries")
    args = parser.parse_args()
    verify(args.profile.absolute(), args.sampling)
