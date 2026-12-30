"""Exercise the real group bridge, including descending and interleaved camera callbacks."""
import argparse
import contextlib
import csv
import hashlib
import itertools
import json
import os
from pathlib import Path
import re
import shutil
import stat
import statistics
import subprocess
import tempfile

DOCS = Path(__file__).resolve().parents[2] / "Docs" / "zh-CN"
OUTPUTS = ("frames.bgr", "audio.pcm", "events.txt", "normalized.aup2", "tracks.txt", "project.aup2")


def check_profile(folder):
    if os.name != "nt" or folder.drive.upper() == "C:" or folder != folder.resolve():
        raise ValueError("Use an isolated non-system drive, without directory links")
    for path in (folder, *folder.parents, folder / "data"):
        if path.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            raise ValueError(path)
    for name in ("qa.marker", "aviutl2.exe", "data/Plugin/QAExport.aux2"):
        if not (folder / name).is_file():
            raise ValueError(f"Missing QA file {name}")
    for name in (*OUTPUTS, "register.request"):
        if os.path.lexists(folder / name):
            raise FileExistsError(folder / name)
    if shutil.disk_usage(folder).free < 256 * 1024**2:
        raise OSError("Need 256 MiB free in the isolated profile")


def capture(folder, project, frames, draws, width=640, height=360, center=None, inspect_frame=None,
            expected_filters=(), expected_blends=(), expected_scripts=None, expected_fallbacks=0,
            expected_native=None, expected_group=None, hf64=False):
    check_profile(folder)
    if hf64 and center is not None:
        raise ValueError("RGB8 center checks cannot be used with HF64")
    size = width * height * (8 if hf64 else 3)
    if shutil.disk_usage(folder).free < frames * size + 96 * 1024**2:
        raise OSError("Insufficient free space for the current output")
    source = folder / "project.aup2"
    with source.open("xb") as f:
        f.write(project.replace("\n", "\r\n").encode("utf-8"))
    start = subprocess.STARTUPINFO()
    start.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    start.wShowWindow = subprocess.SW_HIDE
    env = dict(os.environ, AUL2_QA_PORTABLE="1", AUL2_QA_SCENE_OUTPUT="1",
               TEMP=str(folder), TMP=str(folder), TMPDIR=str(folder))
    env.pop("AUL2_QA_HF64", None)
    if hf64:
        env["AUL2_QA_HF64"] = "1"
    proc = subprocess.Popen([folder / "aviutl2.exe", source], cwd=folder, env=env, startupinfo=start)
    # A waiting permission dialog or a hung process still owns its output.
    # Never remove its files or terminate another instance of the editor.
    try:
        code = proc.wait(timeout=45)
    except subprocess.TimeoutExpired:
        print(f"Inspect isolated host PID {proc.pid} in {folder}", flush=True)
        raise
    try:
        lines = (folder / "events.txt").read_text(encoding="utf-8").splitlines()
        stats = {k: int(v) for k, v in (line.rsplit(" ", 1) for line in lines)}
        expected = {"complete": frames, "video_frames": frames, "last_frame": frames - 1,
                    "width": width, "height": height, "snapshot": 1, "closed_output": 1,
                    "reset_isolated_scene": 1, "standard": draws, "fallback": expected_fallbacks}
        if hf64:
            expected["hf64"] = 1
        if expected_scripts is not None:
            expected["script"] = expected_scripts
        if expected_native is not None:
            expected["native"] = expected_native
        if code or any(stats.get(k) != v for k, v in expected.items()):
            raise RuntimeError((code, stats))
        saved = (folder / "normalized.aup2").read_text(encoding="utf-8-sig")
        group = draws > 0 if expected_group is None else expected_group
        if saved.count("effect.name=GfxCore Layer Output\n") != int(group):
            raise RuntimeError("Wrong number of automatic groups")
        layers = {line for line in project.splitlines() if line.startswith("layer=")}
        missing = layers.difference(saved.splitlines())
        if missing:
            raise RuntimeError(f"Missing layer numbers in host snapshot: {sorted(missing)}")
        for blend in expected_blends:
            if f"合成モード={blend}\n" not in saved:
                raise RuntimeError(f"Blend not enabled in snapshot: {blend}")
        if "clipping=1\n" in project and "clipping=1\n" not in saved:
            raise RuntimeError("Host did not enable explicit clipping")
        def equivalent(value, want):
            if value == want:
                return True
            try:
                return float(value) == float(want)
            except (ValueError, TypeError):
                return False

        for effect, settings in expected_filters:
            sections = saved.split(f"effect.name={effect}\n")[1:]
            if not sections:
                raise RuntimeError(f"Missing filter in host snapshot: {effect}")
            # Repeated filters can carry different settings. All requested
            # fields must match the same instance in the normalized file.
            fields = [item.split("=", 1) for item in settings.splitlines()]
            for tail in sections:
                values = dict(line.split("=", 1) for line in tail.split("\n[", 1)[0].splitlines() if "=" in line)
                if all(equivalent(values.get(k), v) for k, v in fields):
                    break
            else:
                raise RuntimeError(f"No instance of {effect} saved with {settings}")
        if "clipping.upper=1\n" in project and "clipping.upper=1\n" not in saved:
            raise RuntimeError("Host did not enable clipping")
        hashes = []
        black = bytes(size)
        with (folder / "frames.bgr").open("rb") as f:
            for index in range(frames):
                block = f.read(size)
                if len(block) != size or block == black:
                    raise RuntimeError(f"Missing or black frame {index}")
                if center is not None:
                    # Analytic center color on black, in RGB order.
                    offset = ((height // 2) * width + width // 2) * 3
                    rgb = block[offset:offset+3][::-1]
                    if any(abs(a-b) > 1 for a, b in zip(rgb, center)):
                        raise RuntimeError(f"Incorrect depth blend on frame {index}: {tuple(rgb)}")
                if inspect_frame:
                    inspect_frame(index, block)
                hashes.append(hashlib.sha256(block).digest())
            if f.read(1):
                raise RuntimeError("Unexpected extra frame data")
        keys = ("complete", "standard", "fallback", "video_us")
        if expected_scripts is not None:
            keys += ("script",)
        if expected_native is not None:
            keys += ("native",)
        return hashes, {key: stats[key] for key in keys}
    finally:
        for name in OUTPUTS:
            path = folder / name
            if path.is_file() and not path.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
                path.unlink()


def verify(folder):
    flat = (DOCS / "GfxCore-Builtin-Group.aup2").read_text(encoding="utf-8-sig")
    camera = (DOCS / "GfxCore-Camera-Order.aup2").read_text(encoding="utf-8-sig")
    # Occupy the top layer only in the generated control project.
    control = re.sub(r"(?m)^layer=([12])$", lambda m: f"layer={int(m[1])-1}", flat)
    baseline, stats = capture(folder, control, 180, 0)
    results = {"host": stats}
    auto, results["auto"] = capture(folder, flat, 180, 360)
    if baseline != auto:
        raise RuntimeError("Flat group differs from standard host output")
    reference = None
    for order in itertools.permutations("234"):
        permutation = "".join(order)
        case = re.sub(r"(?m)^layer=([234])$", lambda m: "layer=" + order[int(m[1])-2], camera)
        actual, results[permutation] = capture(folder, case, 30, 90)
        if reference is None:
            reference = actual
            if len(set(actual)) < 25:
                raise RuntimeError("Camera did not move")
        if reference != actual:
            raise RuntimeError(f"Depth changed with layer order {permutation}")
    deep = (DOCS / "GfxCore-Depth60.aup2").read_text(encoding="utf-8-sig")
    reference = None
    for name, step in (("forward", 1), ("reverse", -1), ("shuffle", 17)):
        def reorder(match):
            layer = int(match[1])
            if layer == 1:
                return match[0]  # camera
            slot = 59 - (layer - 2) if step == -1 else (layer - 2) * step % 60
            return f"layer={slot + 2}"
        project = re.sub(r"(?m)^layer=(\d+)$", reorder, deep)
        current, results[f"60_{name}"] = capture(folder, project, 12, 720, center=(85, 57, 38))
        if reference is None:
            reference = current
        if reference != current:
            raise RuntimeError(f"Transparent stack changed with order {name}")
    print(json.dumps(results, indent=2))


def verify_filters(folder):
    """Compare final color and actual A8 clip callbacks with a same-layer control."""
    import numpy as np

    filters = (
        ('グラデーション', '角度=43'),
        ('特定色域変換', '変換前の色=ffad32'),
        ('クロマキー', '基準色=ffad32'),
        ('ルミナンスキー', '基準輝度=2500'),
        ('カラーキー', '基準色=ffad32'),
        ('エッジ抽出', '透明度エッジを抽出=1'),
        ('クリッピング', '左=37'),
        ('斜めクリッピング', '角度=34'),
        ('扇クリッピング', '範囲角=156'),
        ('マスク', 'サイズ=125'),
        ('リサイズ', '拡大率=83'),
        ('領域拡張', '左=38'),
        ('レンズブラー', '範囲=8'),
        ('放射ブラー', '範囲=26'),
        ('方向ブラー', '角度=75'),
        ('境界ぼかし', '範囲=12'),
        ('シャープ', '強さ=55'),
        ('ノイズ除去', '範囲=3'),
        ('グロー', '強さ=52'),
        ('発光', '拡散=27'),
        ('閃光', '強さ=15'),
        ('拡散光', '拡散=19'),
        ('ドロップシャドウ', 'X=30'),
        ('凸エッジ', '幅=11'),
        ('拡張色調補正', '彩度::ゲイン=32'),
        ('グラデーションマップ', '強さ=60'),
        ('インターレース解除', '解除方法=奇数'),
        ('ノイズ', 'シード=124'),
        ('波紋', '波紋数=2'),
        ('ラスター', '横幅=53'),
        ('極座標変換', '回転=31'),
        ('ディスプレイスメントマップ', '変形X=21'),
        ('画像ループ', '横回数=2'),
        ('フェード', 'イン=0.02\nアウト=0.02'),
        ('ワイプ', 'イン=0.02\nアウト=0.02'),
        ('振動', 'X=28'),
        ('座標', 'X=31'),
        ('拡大率', '拡大率=75'),
        ('透明度', '透明度=21'),
        ('回転', 'Z=22'),
        ('色調補正', '明るさ=15'),
        ('ぼかし', '範囲=8'),
        ('単色化', '強さ=66'),
        ('縁取り', 'サイズ=4'),
        ('モザイク', 'サイズ=22'),
        ('色ずれ', 'ずれ幅=11'),
    )
    flat = (DOCS / "GfxCore-Builtin-Group.aup2").read_text(encoding="utf-8-sig")
    header, circle = flat.split("[1]\n", 1)
    frames = 3 * len(filters)
    project = header.replace("frame=0,179", f"frame=0,{frames - 1}")
    for i, (name, setting) in enumerate(filters):
        part = circle.replace("frame=0,179", f"frame={3*i},{3*i+2}")
        part = part.replace("[1.1]", f"[1.1]\neffect.name={name}\n{setting}\n[1.2]")
        project += f"[{i+1}]\n" + part.replace("[1.", f"[{i+1}.").rstrip() + "\n"
    clipped = (flat.replace("0,179", "0,17")
               .replace("[0.1]", "[0.1]\neffect.name=ぼかし\n範囲=12\n[0.2]")
               .replace("X=64.00", "X=14.00").replace("layer=2", "layer=2\nclipping.upper=1\ncamera=0"))
    for key, auto, count, draws in (("filters", project, frames, 2*frames), ("clip", clipped, 18, 54)):
        # Do not renumber layers. The layer index changes the vibration random seed.
        head, body = auto.split("[0]\n", 1)
        body = re.sub(r"(?m)^\[(\d+)([.\]])", lambda m: f"[{int(m[1])+1}{m[2]}", "[0]\n" + body)
        host = (head + f"[0]\nlayer=0\nframe=0,{count-1}\n[0.0]\n"
                "effect.name=グループ制御\n対象レイヤー数=0\n" + body)
        check_profile(folder)
        if shutil.disk_usage(folder).free < 6 * 640 * 360 * count + 96 * 1024**2:
            raise OSError("Insufficient space for filter comparison")
        changed = peak = 0
        with tempfile.TemporaryFile(dir=folder) as baseline:
            def compare(index, frame):
                nonlocal changed, peak
                left = np.frombuffer(baseline.read(len(frame)), dtype=np.uint8)
                right = np.frombuffer(frame, dtype=np.uint8)
                delta = np.abs(np.subtract(left, right, dtype=np.int16))
                if delta.max() > 1:
                    label = filters[index // 3][0] if key == "filters" else key
                    raise RuntimeError(f"{label} frame {index} channel error {delta.max()}")
                changed += int(np.count_nonzero(delta.reshape(-1, 3).any(axis=1)))
                peak = max(peak, int(delta.max()))

            expected = filters if key == "filters" else (("ぼかし", "範囲=12"),)
            capture(folder, host, count, 0, inspect_frame=lambda i, b: baseline.write(b),
                    expected_filters=expected)
            baseline.seek(0)
            _, stats = capture(folder, auto, count, draws, inspect_frame=compare,
                               expected_filters=expected)
        print(json.dumps(dict(case=key, changed_pixels=changed, max_channel_delta=peak, **stats)), flush=True)


BENCHMARKS = (
    ("Builtin-Group", 640, 360, 180, 2),
    ("Moving-Tiles", 1920, 1080, 46, 25),
    ("Camera-Pair", 640, 360, 180, 2),
    ("Depth60", 640, 360, 12, 60),
)


def benchmark(folder, rounds, pixels=False, only=None, pixel_report=None):
    check_profile(folder)
    report = []
    if pixels:
        import numpy as np
    # Only the synthetic native control occupies the first layer. Keep the
    # object order, input and transform tracks identical for each A/B pair.
    for name, width, height, frames, layers in BENCHMARKS:
        if only and name != only:
            continue
        auto = (DOCS / f"GfxCore-{name}.aup2").read_text(encoding="utf-8-sig")
        host = re.sub(r"(?m)^layer=(\d+)$", lambda m: f"layer={int(m[1])-1}", auto)
        times = {"host": [], "auto": []}
        reference = {}
        errors, centers = [], {}
        submitted, fallbacks = [], []
        # Only the first pair needs a raw reference. Verify all other
        # exports against the complete sequence of per-frame digests.
        def inspect(index, block):
            if not index:
                pos = 3 * ((height // 2) * width + width // 2)
                centers[key] = list(block[pos:pos+3][::-1])
            if direct:
                baseline.write(block)
                return
            if not index:
                baseline.seek(0)
            prev = np.frombuffer(baseline.read(len(block)), dtype=np.uint8)
            now = np.frombuffer(block, dtype=np.uint8)
            delta = np.abs(np.subtract(now, prev, dtype=np.int16)).reshape(-1, 3)
            peak = delta.max(axis=1)
            errors.append((int(np.count_nonzero(peak)), int(peak.max()),
                           int(delta.sum()), int(np.count_nonzero(peak > 1))))

        for i in range(rounds):
            inspect_pair = pixels and not i
            if inspect_pair and shutil.disk_usage(folder).free < 6 * width * height * frames + 96 * 1024**2:
                raise OSError("Insufficient space for paired comparison")
            with (tempfile.TemporaryFile(dir=folder) if inspect_pair else contextlib.nullcontext()) as baseline:
                for key in (("host", "auto") if i % 2 == 0 else ("auto", "host")):
                    direct = key == "host"
                    hashes, stats = capture(folder, host if direct else auto, frames,
                                            0 if direct else layers * frames, width, height,
                                            inspect_frame=inspect if inspect_pair else None)
                    if reference.setdefault(key, hashes) != hashes:
                        raise RuntimeError(f"Output changed between rounds for {name} {key}")
                    if name in ("Moving-Tiles", "Camera-Pair") and len(set(hashes)) < frames // 2:
                        raise RuntimeError(f"Motion missing in {name} {key}")
                    if not direct:
                        submitted.append(stats["standard"])
                        fallbacks.append(stats["fallback"])
                    times[key].append(stats["video_us"])
        different = sum(a != b for a, b in zip(reference["host"], reference["auto"]))
        if name == "Builtin-Group" and different:
            raise RuntimeError("Flat group differs from host")
        pixel_stats = {}
        if pixels:
            counts, maximum, total, over_one = zip(*errors)
            if len(errors) != frames:
                raise RuntimeError(f"Incomplete frame comparison for {name}")
            if pixel_report:
                report.extend((name, i, *row) for i, row in enumerate(errors))
            pixel_stats = dict(changed_pixels=sum(counts), max_channel_delta=max(maximum),
                               mean_abs_delta=sum(total) / (3 * width * height * frames),
                               over_one=sum(over_one), first_center_rgb=centers)
        print(json.dumps({"project": name, "frames": frames, "different_frames": different,
                          "pixels": pixel_stats, "auto_draws": submitted, "fallback": fallbacks,
                          "video_us": times, "median_us": {
                              k: statistics.median(v) for k, v in times.items()}}), flush=True)
    if pixel_report:
        with pixel_report.open("x", encoding="utf-8", newline="") as f:
            writer = csv.writer(f, lineterminator="\n")
            writer.writerow(("project", "frame", "changed_pixels", "max_channel_delta",
                             "total_abs_delta", "over_one"))
            writer.writerows(report)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", type=Path, required=True, help="Prepared, trusted QA portable folder")
    parser.add_argument("--benchmark", type=int, default=0, metavar="ROUNDS",
                        help="Alternate paired native and automatic exports, then report video time")
    parser.add_argument("--only", choices=[case[0] for case in BENCHMARKS],
                        help="Run a single benchmark without changing the paired comparison")
    parser.add_argument("--pixels", action="store_true",
                        help="Measure absolute BGR differences on the first benchmark pair (requires NumPy)")
    parser.add_argument("--pixel-report", type=Path,
                        help="Save first-pair BGR differences for each frame to a new CSV (implies --pixels)")
    parser.add_argument("--filters", action="store_true",
                        help="Compare 46 stock effects and an A8 clipping pass (requires NumPy)")
    args = parser.parse_args()
    if args.filters and args.benchmark:
        parser.error("--filters and --benchmark are separate tests")
    if args.pixel_report:
        if args.pixel_report.exists():
            parser.error("--pixel-report requires a new file")
        args.pixels = True
    if (args.pixels or args.only) and not args.benchmark:
        parser.error("--pixels and --only require --benchmark")
    if args.benchmark < 0:
        parser.error("Rounds must be non-negative")
    if args.filters:
        verify_filters(args.profile.absolute())
    elif args.benchmark:
        benchmark(args.profile.absolute(), args.benchmark, args.pixels, args.only, args.pixel_report)
    else:
        verify(args.profile.absolute())
