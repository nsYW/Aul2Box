"""Exercise the bundled particle stack as inline Script Control in the isolated host."""
import argparse
from pathlib import Path
import sys
import tempfile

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
    setup = (args + " p_defer=2; p_prewarm=3; at_x=obj.frame==2 and -160 or 160; "
             "join_at=obj.frame==0 and 0 or 1; join_wf=obj.frame==3 and 1 or 0; wf_wx=220; ")
    script = (setup + code).replace("\\", "\\\\")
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

    # Compare the real file reader to the same expression as an inline
    # attachment. Script Control has no io library. A Unicode path ensures
    # that an ANSI-only file reader cannot silently pass this check.
    example = Path(__file__).resolve().parents[2] / "Examples" / "Particle-Orbit.txt"
    expr = "\\n".join(line for line in example.read_text("utf8").splitlines()
                      if line and not line.startswith("--"))

    def variant(params):
        results = []
        program = (setup + params + "; " + code).replace("\\", "\\\\")
        capture(folder, scene.replace(script, program), 4, 0,
                inspect_frame=lambda i, b: results.append(bytes(b)))
        assert len(results) == 4 and all(any(b) for b in results)
        return results

    with tempfile.TemporaryDirectory(dir=folder) as scratch:
        path = Path(scratch) / "粒子アニメ이션.txt"
        path.write_bytes(example.read_bytes())
        base = variant('po_extra=0')
        extra = variant('po_extra=4')
        inline = variant(f'po_extra=4; po_stack="{expr}"')
        external = variant(f'po_extra=4; po_anim="{path.as_posix()}"')
        for i in range(4):
            assert base[i] != extra[i] and extra[i] != inline[i], ("inactive animation", i)
            assert external[i] == inline[i], ("attachment differs", i, external[i] == extra[i])
        print("Stacked animation and file vs inline particle transforms passed on all 4 frames")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", type=Path, required=True)
    verify(parser.parse_args().profile)
