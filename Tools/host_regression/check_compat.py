"""Check the full output of Tools/host_regression/compat/01_compat.aup2."""
import argparse
import csv
import hashlib
import json
from pathlib import Path

import numpy as np

from compare import inspect


def verify(folder: Path, csv_path: Path):
    meta = inspect(folder)
    if meta["errors"]:
        raise ValueError(meta["errors"][:4])
    fixture = Path(__file__).with_name("compat")
    if meta["project"] != hashlib.sha256((fixture/"01_compat.aup2").read_bytes()).hexdigest():
        raise ValueError("Unexpected input project")
    project = (folder/"normalized.aup2").read_text(encoding="utf-8-sig").splitlines()
    for line in ("点数=32", "頂点数=10000", "追加頂点数=16", "一括加速度=1", "列数=100",
                 "行数=100", "処理回数=2", "旧初期座標=1", "方式=メディアンカット", "方式=パレット適用"):
        if line not in project:
            raise ValueError(f"Missing saved parameter {line}")
    cases = {}
    for i, name in enumerate(("Raw", "GPU2", "Wu2", "KMeans2", "Wu8", "KMeans8")):
        cases.update(dict.fromkeys(range(i*10, i*10+10), name))
    with (fixture/"cases.csv").open(encoding="utf-8", newline="") as f:
        for start, label, length in csv.reader(f):
            cases.update(dict.fromkeys(range(int(start), int(start)+int(length)), label))
    expected = {"Raw": 491, "Wu2": 2, "KMeans2": 2, "Wu8": 8, "KMeans8": 8,
                "MedianCut": 8, "Refined": 4, "Grid": 4, "Fixed": 2, "KMeans1": 1}
    hashes, nonempty, counts = {}, set(), {}
    with (folder/"frames.bgr").open("rb") as stream, csv_path.open("w", newline="", encoding="utf-8-sig") as log:
        writer = csv.writer(log)
        writer.writerow(["frame", "case", "sha256", "center_colors_first_frame", "nonblack"])
        for i in range(600):
            case = cases[i]
            buf = stream.read(1920*1080*3)
            digest = hashlib.sha256(buf).hexdigest()
            is_new = case not in hashes
            hashes.setdefault(case, set()).add(digest)
            frame = np.frombuffer(buf, np.uint8).reshape(1080, 1920, 3)
            if is_new:
                bgr = frame[284:796, 704:1216].astype(np.uint32)
                counts[case] = len(np.unique(bgr[:, :, 0] + 256*bgr[:, :, 1] + 65536*bgr[:, :, 2]))
            lit = bool(frame.any())
            if lit:
                nonempty.add(case)
            writer.writerow([i, case, digest, counts[case] if is_new else "", int(lit)])
    # The gradient contains no sharp edge. The icon must have an actual Canny response.
    for case in ("CannyStep", "Tracking", "Vertices", "Snap", "100x100", "CameraInfo",
                 "April", "Particles", "Materials", "RGB", "ティーカップ", "律部屋テーブル",
                 "AviUtlアイコン", "小屋", "マウスポインタ", "Corners"):
        if case not in nonempty:
            raise ValueError(f"No output in {case}")
    for case, count in expected.items():
        if counts[case] != count or len(hashes[case]) != 1:
            raise ValueError(f"Palette mismatch or flicker in {case}, got {counts[case]} colors")
    for a, b in (("Wu2","KMeans2"), ("Wu8","KMeans8"), ("Box10","Box11"), ("Box300","Box11"),
                 ("MLS12","MLS32"), ("Tri1000","Tri10000"), ("Raw","GPU2"), ("Raw","MLS1")):
        if hashes[a] & hashes[b]:
            raise ValueError(f"Indistinguishable outputs for {a} and {b}")
    print(json.dumps({"frames": len(cases), "cases": len(hashes), "palette": expected}))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("export", type=Path)
    parser.add_argument("report", type=Path)
    args = parser.parse_args()
    verify(args.export, args.report)
