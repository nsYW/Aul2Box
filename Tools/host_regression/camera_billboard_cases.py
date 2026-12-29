"""Check Script2 billboards with an off-axis camera and a non-square card."""
import argparse
from pathlib import Path
import re
import tempfile

import numpy as np

from camera_draw_cases import fixture as camera_project
from standard_output import capture, check_profile


SHAPES = {
    'center': 'obj.draw()',
    'offset': 'obj.draw(164,-81,65)',
    'local': 'obj.draw(-115,43,26,1,.85,21,-32,17)',
    'pivot': 'obj.cx=14 obj.cy=17 obj.cz=19 obj.draw(30,-22,65,1,.9,32,17,-23)',
    'uv': 'obj.drawpoly({{-98,-64,0,0,0},{98,-64,0,1,0},{98,64,0,1,1},{-98,64,0,0,1}},4)',
    'color': ('obj.drawpoly({{-88,-65,0,1,.1,.1,1},{78,-37,32,.1,1,.1,1},'
              '{36,68,-20,.1,.1,1,1}},3,.9)'),
}
CASES = [(label, mode, f"obj.setoption('billboard',{mode}) {draw}")
         for label, draw in SHAPES.items() for mode in range(4)]
GROUP = "X=16\nY=-23\nZ=45\n拡大率=89\nX軸回転=21\nY軸回転=14\nZ軸回転=-31"


def fixture(active, cases=CASES, group='', roll=26):
    text = camera_project(active, [item[2] for item in cases], True, group)
    return (text.replace('図形の種類=円', '図形の種類=四角形')
            .replace('縦横比=0.00', '縦横比=35.00')
            .replace('X=-450.00,450.00,直線移動,0', 'X=465')
            .replace('Y=-120.00', 'Y=-385')
            .replace('傾き=0.00', f'傾き={roll}'))


def pair(active):
    # One export contains both controls. Keep the two cameras disjoint so
    # the same relative frame selects the same Script2 case in each half.
    plain = fixture(active)
    grouped = fixture(active, group=GROUP)
    body = grouped[grouped.index('[0]\n'):]
    body = re.sub(r'(?m)^\[(\d+)([.\]])', lambda m: '[' + str(2 + int(m[1])) + m[2], body)
    body = re.sub(r'(?m)^frame=0,\d+', f'frame={len(CASES)},{2*len(CASES)-1}', body)
    return plain.rstrip() + '\n' + body


def verify(profile):
    check_profile(profile)
    frames = 2 * len(CASES)
    with tempfile.TemporaryFile(dir=profile) as ref:
        hashes, host = capture(profile, pair(False), frames, 0,
                               expected_scripts=0, inspect_frame=lambda _, block: ref.write(block))
        for start in range(0, frames, 4):
            if len(set(hashes[start:start+4])) != 4:
                raise RuntimeError(f'Indistinguishable host billboard modes at frame {start}')
        if hashes[:len(CASES)] == hashes[len(CASES):]:
            raise RuntimeError('Group transform is inactive')
        ref.seek(0)
        errors = {}
        peaks = []

        def compare(i, block):
            a = np.frombuffer(ref.read(len(block)), 'u1')
            b = np.frombuffer(block, 'u1')
            d = np.abs(np.subtract(a, b, dtype=np.int16)).reshape(-1, 3)
            peaks.append(int(d.max()))
            if peaks[-1] > 1:
                section, index = divmod(i, len(CASES))
                key = (('plain', 'grouped')[section], *CASES[index][:2])
                errors[key] = (peaks[-1], int((d > 1).any(axis=1).sum()))

        _, bound = capture(profile, pair(True), frames, 0,
                           expected_scripts=2*sum(item[2].count('obj.draw') for item in CASES),
                           inspect_frame=compare)
    print(dict(host=host, bound=bound, exact=peaks.count(0), peak=max(peaks)), flush=True)
    if errors:
        raise RuntimeError(errors)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path)
    args = parser.parse_args()
    verify(args.profile)
