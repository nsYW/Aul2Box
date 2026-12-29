"""Compare framebuffer obj.draw on bound and unbound Script2 objects."""
import argparse
import json
from pathlib import Path
import re
import tempfile

import numpy as np

from bind_cases import CASES as TEMP_CASES, facade, project
from standard_output import capture, check_profile


CASES = TEMP_CASES + [
    "obj.draw(-110,-11,0,.7,.5) obj.draw(110,11,0,.7,.5)",
    "obj.ox=10 obj.zoom=.75 obj.rz=15 obj.draw(-75,20,0,.45,.85,0,0,-10) obj.draw(75,0,0,.8,.7)",
    "obj.draw() obj.effect('単色化','色',0x36821f) obj.draw(82,43,0,.4,.9)",
    "obj.oz=100 obj.ox=45 obj.draw(42,15,55,1,.4,20,-42,30)",
    "obj.cx=10 obj.cy=-5 obj.cz=12 obj.draw(25,10,10,.9,.8,20,-35,20)",
    "obj.ox=44 obj.oy=32 obj.oz=15 obj.draw(-12,11,51,.7,.85,0,0,25)",
    "obj.drawpoly({{-65,-85,0,1,0,0,.7},{70,-50,0,0,1,0,.5},{80,50,0,0,0,1,1}},3,.8)",
    "obj.drawpoly({{-65,-85,0,1,0,0,.7},{70,-50,0,0,1,0,.5},{80,50,0,0,0,1,1},{-80,50,0,1,1,1,.1}},4,.8)",
    "obj.ox=20 obj.oy=30 obj.alpha=.45 " + TEMP_CASES[21],
    "obj.cx=33 obj.ry=24 obj.rz=33 " + TEMP_CASES[20],
    "obj.drawpoly({{-80,-50,50,0,0},{80,-50,-40,1,0},{80,50,14,1,1},{-80,50,10,0,1}},4,.8)",
    TEMP_CASES[20] + " obj.ox=50 " + TEMP_CASES[21],
    "obj.draw() " + TEMP_CASES[21],
    "obj.setoption('sampler','dot') obj.draw(12,5,0,.68,.9,0,0,17) obj.setoption('sampler')",
]


def fixture(active, pose):
    text = re.sub(r'(?m)^frame=0,\d+', f'frame=0,{len(CASES)-1}', project(False))
    text = text.replace('図形の種類=円', '図形の種類=四角形').replace('縦横比=0.00', '縦横比=35.00')
    if pose:
        for key, val in (('Z軸回転', 21), ('拡大率', 82)):
            text = re.sub(rf'(?m)^{key}=.*', f'{key}={val}.00', text)
    if pose == 2:
        for key, val in (('X', 62), ('Y', -12), ('Z', 85)):
            text = re.sub(rf'(?m)^{key}=.*', f'{key}={val}.00', text)
    cmd = facade() if active else ''
    cmd += ' '.join(f'{"if" if i == 0 else "elseif"} obj.frame=={i} then {body}'
                    for i, body in enumerate(CASES)) + ' end'
    return re.sub(r'(?m)^スクリプト=.*$', lambda _: 'スクリプト='+cmd, text)


def verify(folder, pose, matched=False):
    check_profile(folder)
    stats = []
    scripts = sum(c.count('obj.draw') for c in CASES)
    with tempfile.TemporaryFile(dir=folder) as ref:
        hashes, host = capture(folder, fixture(False, pose), len(CASES), 0, expected_scripts=0,
                               inspect_frame=lambda _, block: ref.write(block))
        if len(set(hashes)) < 19:
            raise RuntimeError("Reference script did not run")
        timings = {}
        if matched:
            # Charge both runs for parsing the identical bridge and creating
            # the proxy. Only the unbound object is used in the control.
            script = fixture(True, pose).replace(facade(), facade() + "obj=original ", 1)
            control, data = capture(folder, script, len(CASES), 0, expected_scripts=0)
            if hashes != control:
                raise RuntimeError("Adding an unused facade altered reference frames")
            timings["unbound"] = data
        ref.seek(0)

        def compare(i, block):
            a = np.frombuffer(ref.read(len(block)), 'u1')
            b = np.frombuffer(block, 'u1')
            d = np.abs(np.subtract(a, b, dtype=np.int16)).reshape(-1, 3)
            stats.append((int(d.max()), int((d > 1).any(axis=1).sum()), int(d.sum())))

        _, bound = capture(folder, fixture(True, pose), len(CASES), 0, expected_scripts=scripts,
                           inspect_frame=compare)
    print(json.dumps(dict(pose=pose, host=host, bound=bound, **timings, peak=max(v[0] for v in stats),
                          over_one=sum(v[1] for v in stats), equal=stats.count((0, 0, 0)),
                          errors={i: v for i, v in enumerate(stats) if v[0] > 1})), flush=True)
    if any(v[0] > 1 for v in stats):
        raise RuntimeError("Framebuffer draw exceeded subpixel edge tolerance")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path)
    parser.add_argument('--matched', action='store_true', help='Time the same inline library with the original object')
    args = parser.parse_args()
    for index in range(3):
        verify(args.profile.absolute(), index, args.matched)
