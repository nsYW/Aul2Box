import sys

import numpy as np
from host1 import init, render, target
from host2 import head, make, run


def one(i, x, y, w, n, rad, aspect, alpha, fill, pts=None, offset=0, repeat=1, col=0xFFFFFF):
    params = f"col=0x{col:06x};fill={fill};r_num={repeat};r_frq=1;"
    if pts:
        params += "pos={" + ",".join(map(str, pts)) + "};"
    return f"""[{i}]
start={i + 1}
end={i + 1}
layer=1
overlay=1
camera=0
[{i}.0]
_name=カスタムオブジェクト
track0={w:.2f}
track1={n:.2f}
track2={rad:.2f}
track3={aspect:.2f}
check0=0
type=11
filter=0
name=多角形
param={params}
[{i}.1]
_name=標準描画
X={x:.1f}
Y={y:.1f}
Z=0.0
拡大率=100.00
透明度={alpha:.1f}
回転={offset:.2f}
blend=0
"""


def cases(light=False, corners=False):
    shapes = [
        (3, 110, 0, (0, -55, 48, 27, -48, 27)),
        (4, 136, 0, (-48, -48, 48, -48, 48, 48, -48, 48)),
        (5, 0, 0, (-61, -45, 51, -15, 10, -3, 38, 62, -39, 37)),
        (2, 0, 0, (-67, -35, 66, 35)),
        (6, 137, 25, (0,) * 12),
        (16, 142, -36, (0,) * 32),
        (4, 0, 0, (-54, -39, 21, 61, 21, 61, 57, -37)),
        (3, 0, 0, (-70, -40, 63, -39, 22, 47)),
        (4, 0, 0, (-50, -32, 50, -32, 50, 32, -50, 32)),
        (3, 105, 0, (0,) * 6),
    ]
    # Kept separate from the calibration set. Use the same foreground on
    # both backgrounds, non-axis-aligned cusps and coincident vertices.
    if corners:
        shapes = [
            (3, 0, 0, (-91, -21, 96, 0, -83, -16)),
            (3, 0, 0, (-86, -4, 79, 11, -87, 5)),
            (4, 0, 0, (-77, 39, 0, -68, 5, 31, 88, 43)),
            (4, 0, 0, (11, -76, 12, -75, 72, 53, -59, 43)),
            (4, 0, 0, (-98, 12, -6, 13, -6, 13, 87, 14)),
            (5, 0, 0, (-61, -38, 73, -39, 16, -1, 70, 47, -75, 43)),
            (6, 0, 0, (-68, -60, 0, -58, 68, -60, 10, 0, 65, 61, -61, 54)),
            (7, 143, -23, (0,) * 14),
            (11, 151, 33, (0,) * 22),
            (16, 163, -12, (0,) * 32),
        ]
    for i in range(600):
        n, r, aspect, pts = shapes[i % 10]
        col = 0xFFFFFF if i % 10 != 7 else 0xF54C23
        if corners:
            col = [0xF1B343, 0x2192EF, 0xA39BC1, 0x33D398, 0xB94973][i % 5]
        yield {
            "n": n,
            "rad": r,
            "w": ([2, 4, 7, 10, 15, 24] if corners else [2, 3, 5, 8, 13, 20])[i // 10 % 6],
            "aspect": aspect,
            "pts": pts,
            "alpha": ([0, 13, 33, 59, 87] if corners else [0, 17, 37, 50, 81])[i // 120],
            "fill": i // 60 % 2,
            "repeat": 3 if i % 10 == 9 and not corners else 1,
            "col": col ^ 0xFFFFFF if light and not corners else col,
            "offset": 0,
        }


def old(name, light=False, corners=False):
    d = target(name)
    s = init(d, 320, 240, 600)
    (d / "script").mkdir()
    src = (d / "exedit.obj").read_bytes().split("@多角形".encode("cp932"))[1].lstrip(b"\r\n").split(b"\n@")[0]
    (d / "script" / "qa.obj").write_bytes(src)
    if light:
        s += """[0]
start=1
end=600
layer=1
overlay=1
camera=0
[0.0]
_name=図形
サイズ=512
縦横比=0.0
ライン幅=4000
type=1
color=ffffff
name=
[0.1]
_name=標準描画
X=0.0
Y=0.0
Z=0.0
拡大率=100.00
透明度=0.0
回転=0.00
blend=0
"""
    for i, opts in enumerate(cases(light, corners)):
        t = one(i, 0, 0, **opts)
        if light:
            t = t.replace(f"[{i}", f"[{i + 1}").replace("layer=1", "layer=2")
        s += t.replace("name=多角形", "name=qa").replace("type=11", "type=0").replace("filter=0", "filter=2")
    render(d, s, 90)
    assert (d / "output.bgr").stat().st_size == 600 * 320 * 240 * 3
    z = np.memmap(d / "output.bgr", mode="r", dtype="u1", shape=(600, 240, 320, 3))
    blank = np.flatnonzero(np.max(z, axis=(1, 2, 3)) == 0)
    print("blanks", len(blank), blank[:12])


def modern(name, light=False, corners=False):
    s = head
    if light:
        s += """[0]
layer=0
frame=0,599
[0.0]
effect.name=図形
図形の種類=四角形
サイズ=2048
縦横比=0.00
ライン幅=4000
色=ffffff
角を丸くする=0
[0.1]
effect.name=標準描画
X=0.00
Y=0.00
Z=0.00
拡大率=100.000
縦横比=0.000
透明度=0.00
合成モード=通常
"""
    for i, opts in enumerate(cases(light, corners)):
        for v in range(5):
            idx = i * 5 + v + int(light)
            t = make(idx, i, i, (v - 2) * 320, mode=v, **opts)
            s += t.replace(f"layer={idx % 5}\n", f"layer={v + int(light)}\n")
    d = run(name, s, 170)
    assert (d / "frames.bgr").stat().st_size == 600 * 1920 * 1080 * 3


if __name__ == "__main__":
    (old if sys.argv[1] == "1" else modern)(sys.argv[2], "--light" in sys.argv, "--corners" in sys.argv)
