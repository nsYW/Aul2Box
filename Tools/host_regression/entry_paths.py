"""Compare normal group output and native render copies against AviUtl2 itself."""
import argparse
import json
from pathlib import Path
import re
import sys
import tempfile

import numpy as np

from layer_cases import example, native_control
from standard_output import capture, check_profile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from render_plan import render_copy, validator

SPAN = 12
SCALE = "座標の拡大縮小(個別オブジェクト)"
CASES = {
    "translate": "スクリプト制御\nスクリプト=obj.ox=obj.ox+obj.frame*3;obj.oy=obj.oy+obj.frame",
    "rotate": "スクリプト制御\nスクリプト=obj.ox=obj.ox+obj.frame*3;obj.rz=obj.rz+math.sin(obj.time*7)*17",
    "scale": "スクリプト制御\nスクリプト=obj.sx=1+obj.time;obj.sy=1-obj.time;obj.alpha=1-obj.frame/20",
    "pendulum": "振り子\n速さ=3\n角度=26\nずらし=0",
    "coordinates": SCALE + "\n拡大率=145\n中心X=72\n中心Y=-29",
    "mosaic": "モザイク\nサイズ=13\nタイル風=0",
    "blur": "ぼかし\n範囲=12\n縦横比=0.00\n光の強さ=0.0\nサイズ固定=0",
    "lens": "レンズブラー\n範囲=8\n光の強さ=32.0\n形状=円\nサイズ固定=0",
    "radial": "放射ブラー\n範囲=24.00\nX=0.0\nY=0.0\nサイズ固定=0",
    "direction": "方向ブラー\n範囲=15\n角度=33.00\nサイズ固定=0",
    "mirror": "ミラー\n境目調整=-14",
    "mirror-gap": "ミラー\n境目調整=19",
    "polar": "極座標変換\n中心幅=48",
    "shift": "色ずれ\nずれ幅=13.00\n角度=-36.00",
    "shift90": "色ずれ\nずれ幅=14.00\n角度=90.00",
    "horizontal": "方向ブラー\n範囲=24\n角度=-90.00\nサイズ固定=0",
}
for label, args in {
        "mosaic": "'モザイク','サイズ',13", "blur": "'ぼかし','範囲',12",
        "lens": "'レンズブラー','範囲',8", "radial": "'放射ブラー','範囲',24",
        "direction": "'方向ブラー','角度',33,'範囲',15", "shift": "'色ずれ','ずれ幅',14,'角度',90",
        "polar": "'極座標変換','中心幅',48"}.items():
    CASES["call-" + label] = f"スクリプト制御\nスクリプト=obj.effect({args})"


def fixture(cases):
    header, rest = example("Builtin-Group").split("[0]\n", 1)
    objects = rest.split("[1]\n", 1)
    for i, effect in enumerate(cases):
        for j, text in enumerate(objects):
            n = 2*i+j
            text = text.replace(f"[{j}.1]", f"[{j}.1]\neffect.name={effect}\n[{j}.2]")
            text = text.replace("frame=0,179", f"frame={SPAN*i},{SPAN*(i+1)-1}")
            header += f"[{n}]\n" + text.replace(f"[{j}.", f"[{n}.").rstrip() + "\n"
    return header


def verify(folder):
    check_profile(folder)
    validate = validator(folder / "data/Plugin/GfxCore/GfxCore.aux2")
    stock = (folder / "script.anm2").read_text(encoding="utf-8-sig")
    animations = {}
    for name in ("振り子", SCALE):
        body = re.search(r"(?ms)^@" + re.escape(name) + r"\n(.*?)(?=^@)", stock)
        if not body:
            raise RuntimeError(f"Missing stock animation {name}")
        animations[name] = body[1]
    invalid = fixture(["ぼかし\n範囲=4,10,直線移動,0", "ぼかし\n範囲=4\n光の強さ=8",
                       "スクリプト制御\nスクリプト=obj.ox=3;obj.draw()", "モザイク\nサイズ=9\nタイル風=1",
                       "レンズブラー\n範囲=8\n形状=六角形", "振り子\n角度=20,22", "放射ブラー\n範囲=9\nX=1",
                       "モザイク\nサイズ=3\nサイズ=5", "ぼかし\n範囲=8\neffect.disabled=1",
                       "方向ブラー\n範囲=15\n角度=90,180", "方向ブラー\n範囲=24",
                       "ミラー\n境目調整=-3\n方向=1", "極座標変換\n中心幅=-1",
                       "色ずれ\nずれ幅=11\n角度=1\ntype=2", "色ずれ\nずれ幅=2\n角度=361",
                       "スクリプト制御\nスクリプト=obj.effect('モザイク','サイズ',12);obj.draw()",
                       "スクリプト制御\nスクリプト=obj.effect('ぼかし','範囲',obj.frame)",
                       SCALE + "\n拡大率=1001"])
    if render_copy(invalid, validate, animations) != (invalid, {}):
        raise RuntimeError("Unsupported descriptor was rewritten")
    project = fixture(CASES.values())
    frames = SPAN * len(CASES)
    source = native_control(project, frames, False)
    copy, changes = render_copy(source, validate, animations)
    if len(changes) != len(CASES)*2 or copy.count("effect.name=") != source.count("effect.name="):
        raise RuntimeError(("Wrong number of compiled slots", changes))
    report = {}
    with tempfile.TemporaryFile(dir=folder) as raw:
        hashes, report["original"] = capture(folder, source, frames, 0, expected_native=0,
                                             inspect_frame=lambda i, b: raw.write(b))
        for i, label in enumerate(CASES):
            if i < 4 and len(set(hashes[i*SPAN:(i+1)*SPAN])) < 6:
                raise RuntimeError(f"Motion was not visible in {label}")
        for name, text, group, native in [("group", project, frames*2, 0), ("plan", copy, 0, frames*2)]:
            raw.seek(0)
            errors = {label: {"pixels": 0, "max": 0} for label in CASES}

            def compare(i, b):
                base = np.frombuffer(raw.read(len(b)), dtype="u1")
                d = np.abs(np.subtract(base, np.frombuffer(b, dtype="u1"), dtype="i2")).reshape(-1, 3)
                item = errors[list(CASES)[i//SPAN]]
                item["pixels"] += int(d.any(axis=1).sum())
                item["max"] = max(item["max"], int(d.max()))

            _, report[name] = capture(folder, text, frames, group, expected_native=native,
                                      expected_scripts=0, inspect_frame=compare)
            report[name]["diff"] = errors
    print(json.dumps(report), flush=True)
    if any(item["max"] > 1 for mode in ("group", "plan") for item in report[mode]["diff"].values()):
        raise RuntimeError("Difference exceeded one channel level")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", type=Path, required=True)
    verify(parser.parse_args().profile.absolute())
