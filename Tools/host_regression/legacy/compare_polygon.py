"""Compare each composited channel, including the unchanged background."""

import csv
import hashlib
import json
import re
import sys

import numpy as np
from host1 import here, target
from polygon import cases

MODES = ("default", "over", "8x8", "16x16", "scan")


def check(source):
    saved = (source / "normalized.aup2").read_text("utf-8-sig")
    if saved.count("effect.name=多角形@ExEdit_Plus") != 3000 or saved.count("\n旧走査線近似=1\n") != 600:
        raise ValueError("Missing effects or scanline parameter")
    events = (source / "events.txt").read_text("ascii").splitlines()
    for line in ("complete 600", "closed_output 1", "width 1920", "height 1080"):
        if line not in events:
            raise ValueError(line)
    return saved


def frames(path, h, w):
    if path.stat().st_size != 600 * h * w * 3:
        raise ValueError(f"Incomplete output {path}")
    return np.memmap(path, mode="r", dtype="u1", shape=(600, h, w, 3))


def digest(a):
    return hashlib.sha256(a.tobytes()).hexdigest()


def compare(old, new, light, writer, baseline=None, corners=False):
    saved = check(new)
    if "finished" not in (old / "probe.log").read_text("cp932", errors="replace"):
        raise ValueError(f"Incomplete AviUtl1 export {old.name}")
    sections = dict(re.findall(r"^\[(\d+(?:\.0|\.1)?)\]\n([^\[]+)", saved, re.MULTILINE))
    a = frames(old / "output.bgr", 240, 320)
    b = frames(new / "frames.bgr", 1080, 1920)
    total = np.zeros((5, 5), dtype=np.int64)
    translucent = np.zeros_like(total)
    prior = frames(baseline / "frames.bgr", 1080, 1920) if baseline else None
    bg = 255 if light else 0
    for i, o in enumerate(cases(light, corners)):
        ref = a[i]
        if np.all(ref == bg) or np.any(ref[0] != bg):
            raise ValueError(f"unexpected reference frame {i}")
        sha = digest(ref)
        for j, mode in enumerate(MODES):
            k = j * 600 + i + int(light)
            info = sections[str(k)]
            fx = sections[f"{k}.0"].splitlines()
            draw = sections[f"{k}.1"].splitlines()
            expected = [
                f"ライン幅={o['w']}",
                f"頂点数={o['n']}",
                f"固定ｻｲｽﾞ={o['rad']}",
                f"縦横比={o['aspect']:.1f}",
                f"色={o['col']:06x}",
                "繰り返し分周=1",
                "座標=" + ",".join(map(str, o["pts"])),
                f"繰り返し描画数={o['repeat']}",
                f"簡易塗り潰し={o['fill']}",
                f"旧走査線近似={int(j == 4)}",
                f"境界16倍={int(j == 3)}",
                f"高精度境界={int(j == 2)}",
                f"境界を通常合成={int(j == 1)}",
            ]
            if (
                f"frame={i},{i}\n" not in info
                or set(expected) - set(fx)
                or f"透明度={o['alpha']:.2f}" not in draw
                or f"X={(j - 2) * 320:.2f}" not in draw
            ):
                raise ValueError((i, j, set(expected) - set(fx), info, draw))
            tile = b[i, 420:660, 160 + 320 * j : 480 + 320 * j]
            if np.all(tile == bg) or np.any(tile[0] != bg):
                raise ValueError(f"unexpected tile {i},{j}")
            if (
                prior is not None
                and j < 4
                and not np.array_equal(tile, prior[i, 420:660, 160 + 320 * j : 480 + 320 * j])
            ):
                raise ValueError(f"Changed previous path {j} at frame {i}")
            diff = np.abs(ref.astype(np.int16) - tile)
            peak = diff.max()
            pix = diff.max(axis=2)
            y, x = np.unravel_index(pix.argmax(), pix.shape)
            stats = (np.count_nonzero(pix), np.count_nonzero(pix > 1), diff.sum(), int(peak == 0))
            total[j, :4] += stats
            total[j, 4] = max(total[j, 4], peak)
            if o["alpha"] > 0:
                translucent[j, :4] += stats
                translucent[j, 4] = max(translucent[j, 4], peak)
            writer.writerow(
                [bg, i, mode, i % 10, o["w"], o["alpha"], o["fill"], *stats, peak, x, y, sha, digest(tile)]
            )
    return total, translucent


def summary(total, n):
    return {
        mode: dict(
            zip(("different_pixels", "above_one", "sum_abs", "identical_frames", "max"), map(int, row)),
            mae=float(row[2]) / (n * 320 * 240 * 3),
            frames=n,
        )
        for mode, row in zip(MODES, total)
    }


def main(old, new, report, baseline=None, *, corners=False):
    baselines = [here / baseline if baseline else None, None]
    if baseline and baseline.endswith("-0") and (here / (baseline[:-1] + "1")).is_dir():
        baselines[1] = here / (baseline[:-1] + "1")
    out = target(report)
    out.mkdir()
    with (out / "frames.csv").open("w", encoding="utf-8-sig", newline="") as f:
        w = csv.writer(f)
        w.writerow(
            [
                "background",
                "frame",
                "mode",
                "shape",
                "width",
                "transparency",
                "fill",
                "different_pixels",
                "above_one",
                "sum_abs",
                "exact",
                "peak",
                "x",
                "y_bgr_row",
                "old_sha256",
                "new_sha256",
            ]
        )
        t, semi = zip(
            *(
                compare(
                    here / f"{old}-{k}",
                    here / f"{new}-{k}",
                    k,
                    w,
                    baselines[k],
                    corners,
                )
                for k in [0, 1]
            )
        )
    all_rows = t[0] + t[1]
    all_rows[:, 4] = np.maximum(t[0][:, 4], t[1][:, 4])
    data = {"black": summary(t[0], 600), "white": summary(t[1], 600), "both": summary(all_rows, 1200)}
    merged = semi[0] + semi[1]
    merged[:, 4] = np.maximum(semi[0][:, 4], semi[1][:, 4])
    data["translucent"] = summary(merged, 2 * sum(o["alpha"] > 0 for o in cases(corners=corners)))
    if baseline:
        data["unchanged_black_baseline_modes"] = list(MODES[:4])
    if baselines[1]:
        data["unchanged_white_baseline_modes"] = list(MODES[:4])
    (out / "summary.json").write_text(json.dumps(data, indent=2), encoding="utf8")
    print(data["both"])
    for bg in ("black", "white"):
        if data[bg]["scan"]["sum_abs"] >= data[bg]["default"]["sum_abs"]:
            raise ValueError(f"{bg} no improvement")


if __name__ == "__main__":
    main(*(s for s in sys.argv[1:] if s != "--corners"), corners="--corners" in sys.argv)
