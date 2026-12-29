"""Exercise the bundled particle stack as inline Script Control in the isolated host."""
import argparse
from pathlib import Path
import sys

import numpy as np

from standard_output import capture, DOCS

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import group_particles as particles
import verify_all as v


def verify(folder):
    body = particles.fields(particles.PACK.read_text(encoding="utf8"))[particles.BODY]
    # Script Control supplies no sliders. Declare the same locals as a newly
    # added Script2 effect, then change only the target and wind across frames.
    controls = v._parse_header_bindings(body, 0)[0].splitlines()
    args = " ".join("local " + line + ";" for line in controls)
    code = " ".join(line.split("--", 1)[0].strip() for line in body.splitlines()
                    if not line.startswith(("@", "--")))
    script = (args + " p_defer=2; p_prewarm=3; at_x=obj.frame==2 and -160 or 160; "
              "join_at=obj.frame==0 and 0 or 1; join_wf=obj.frame==3 and 1 or 0; wf_wx=220; "
              + code).replace("\\", "\\\\")
    base = (DOCS / "GfxCore-Layer-Depth.aup2").read_text("utf-8-sig").split("[0]\n")[0]
    scene = base + f"""[0]
layer=0
frame=0,3
[0.0]
effect.name=図形
図形の種類=四角形
サイズ=96
色=ffcc44
[0.1]
effect.name=スクリプト制御
スクリプト={script}
[0.2]
effect.name=標準描画
X=0.00
Y=0.00
Z=0.00
拡大率=100.00
"""
    centers = []

    def measure(index, block):
        rgb = np.frombuffer(block, dtype=np.uint8).reshape(360, 640, 3)
        y, x = np.where(rgb.max(axis=2) > 4)
        assert 1000 < x.size < 150000, (index, x.size)
        centers.append(float(x.mean()) - 320)
        print(index, x.size, round(centers[-1], 2), round(y.mean() - 180, 2))

    print(capture(folder, scene, 4, 0, inspect_frame=measure)[1])
    plain, right, left, wind = centers
    assert left + 40 < plain < right - 40 and wind > right + 20, centers


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", type=Path, required=True)
    verify(parser.parse_args().profile)
