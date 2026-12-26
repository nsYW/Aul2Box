"""Render each v2 route in the same portable profile as the polygon runs."""

import csv
import re
import sys
from pathlib import Path

from host1 import here, project
from host2 import head, run
from routes import CASE_IDS, INCLUDE_OPTIONAL, ROUTES


def params(row, alt):
    key = row["current_section"]
    src = (
        (project / "Script" / row["current_file"])
        .read_text("utf-8-sig")
        .split("@" + key + "\n")[1]
        .split("\n@")[0]
    )
    opts = []
    if row["controls"]:
        k, v = row["controls"].split("=")
        decl = re.search(r"^--(check|select)@" + re.escape(k) + r":(.+)$", src, re.MULTILINE)
        if decl[1] == "check":
            name = decl[2].split(",")[0]
        else:
            data = decl[2].split(",")
            name = data[0].split("=")[0]
            v = next(x.rsplit("=", 1)[0] for x in data[1:] if x.endswith("=" + v))
        opts.append(f"{name}={v}")
    if alt:
        for match in re.finditer(
            r"^--track@\w+:([^,\n]+),([^,\n]+),([^,\n]+),([^,\n]+),([^,\n]+)", src, re.MULTILINE
        ):
            try:
                a, b, x, h = map(float, match.groups()[1:])
            except ValueError:
                continue
            if a <= x <= b and h > 0 and a + h <= b:
                y = x + h if x + h <= b else x - h
                opts.append(f"{match[1]}={y:g}")
                break
    return opts


def scene(row, j, alt, assets):
    start = j * 2
    file = Path(row["current_file"])
    key = row["current_section"]
    title = key + file.stem
    body = f"[{j}]\nlayer=0\nframe={start},{start + 1}\n"
    if int(row["id"]) == 131:
        body = body.replace("layer=0", "layer=1")
    part = 0

    def add(name, options):
        nonlocal part, body
        body += f"[{j}.{part}]\neffect.name={name}\n"
        body += "".join(x + "\n" for x in options)
        part += 1

    opts = params(row, alt)
    if key in ("画面外から登場", "ランダム方向から登場", "ランダム間隔で落ちながら登場"):
        opts.append(f"時間={0.01 if alt else 0.02}")
        if key == "ランダム間隔で落ちながら登場":
            opts.append("間隔=0")
    if key == "3Dモデル":
        opts = [
            "形式種別=PMD読込",
            f"モデル={assets / 'fixture.pmd'}",
            "ボーン番号=1",
            f"骨Z回転={alt * 25}",
        ] + opts
    if key == "螺旋カメラ" and alt:
        opts += ["動作種=VMD読込", f"VMD指定={assets / 'camera.vmd'}"]
    if file.suffix == ".cam2":
        add("カメラ制御", ["Z=-1024.00", "視野角=45.00", "対象レイヤー数=1"])
        add(title, opts)
    else:
        if file.suffix == ".obj2":
            add(title, opts)
        else:
            if int(row["id"]) in range(200, 216) or key == "文字組版":
                add(
                    "テキスト",
                    [
                        "サイズ=52",
                        "フォント=Yu Gothic UI",
                        "テキスト=ABCD",
                        "文字色=eeab40",
                        "文字毎に個別オブジェクト=1",
                    ],
                )
            else:
                add("図形", ["図形の種類=四角形", f"サイズ={96 + 24 * alt}", "ライン幅=4000", "色=9adc71"])
            if file.suffix == ".anm2":
                add(title, opts)
        x = "0.00"
        if file.suffix == ".tra2":
            x = f"-60.00,60.00,{title},0|{2 * alt},8,0,0,1,0,0,0,1,0"
        add("標準描画", [f"X={x}", "Y=0.00", "拡大率=100.000", "透明度=0.00", "合成モード=通常"])
    return body, title, opts


def main(name, prefix):
    assets = here / (prefix + ("-10" if INCLUDE_OPTIONAL else "-09"))
    rows = [r for r in csv.DictReader(ROUTES.open(encoding="utf8")) if int(r["id"]) in CASE_IDS]
    entries = []
    src = head
    for r in rows:
        for alt in (0, 1):
            j = len(entries)
            body, label, opts = scene(r, j, alt, assets)
            src += body
            entries.append([int(r["id"]), 2 * j, alt, label, ";".join(opts)])
    if len(entries) * 2 > 480:
        raise ValueError("Too many frames")
    j = len(entries) - 1
    # Exercise all three text categories with the host's actual control bindings.
    for start, category, mode in [
        (len(entries) * 2, "定番登場", "定番種別=波揺れ"),
        (520, "拡張演出", "拡張種別=ぽよよん"),
        (560, "自由配置・円形", "配置方式=円弧・円形"),
    ]:
        j += 1
        end = 519 if start < 520 else start + 39
        src += f"""[{j}]
layer=0
frame={start},{end}
[{j}.0]
effect.name=テキスト
サイズ=72.00
フォント=Yu Gothic UI
テキスト=ABCDEF
文字色=ffaac8
文字毎に個別オブジェクト=1
[{j}.1]
effect.name=TA定番演出@Aul2Box_Text
カテゴリ={category}
{mode}
[{j}.2]
effect.name=標準描画
X=0.00
Y=0.00
拡大率=100.00
透明度=0.00
"""
    # An empty framebuffer gives the glass shader nothing to refract.
    for key, start, _, _, _ in entries:
        if key == 131:
            j += 1
            src += f"""[{j}]
layer=0
frame={start},{start + 1}
[{j}.0]
effect.name=図形
図形の種類=四角形
サイズ=256
ライン幅=4000
色=edbd7b
[{j}.1]
effect.name=標準描画
X=0.00
Y=0.00
拡大率=100.00
透明度=0.00
"""
    for _, start, _, title, _ in entries:
        if title.endswith("@Aul2Box_Camera"):
            j += 1
            src += f"""[{j}]
layer=1
frame={start},{start + 1}
[{j}.0]
effect.name=図形
図形の種類=四角形
サイズ=128
色=70cc3f
[{j}.1]
effect.name=標準描画
X=32.00
Y=0.00
Z=30.00
拡大率=100.00
透明度=0.00
"""
    d = run(name, src, 180, files=sorted({r["current_file"] for r in rows}))
    with (d / "cases.csv").open("w", encoding="utf-8-sig", newline="") as f:
        csv.writer(f).writerows(entries)


if __name__ == "__main__":
    main(*sys.argv[1:])
