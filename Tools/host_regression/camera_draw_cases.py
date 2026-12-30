"""Compare native Script2 camera draws with the host's original calls."""
import argparse
from pathlib import Path
import re
import tempfile

import numpy as np

from bind_cases import CASES, facade
from layer_cases import example
from draw_options_cases import cases as option_cases
from sprite_cases import project
from standard_output import capture, check_profile


IMAGES = CASES[:20] + [
    'obj.draw(-30,0,50) obj.draw(20,10,-60,1,.5)',
    'obj.draw(-30,0,-60) obj.draw(20,10,50,1,.5)',
    'obj.draw(-30,0,0,1,.58,0,38) obj.draw(20,0,0,1,.68,0,-50)',
    'obj.draw(-30,-20,0,.9,.6) obj.draw(20,20,0,1,.45)',
]


def depth_strips(n):
    # One textured quad per strip. Sixteen quads exhaust the 32-triangle
    # local resolve limit. The next quad must use the full gather.
    return ("local t={} for i=0," + str(n-1) + " do local x,z=-102+i*12,i*3-24 "
            "t[#t+1]={x,-40,z,0,0} t[#t+1]={x+10,-40,z,1,0} "
            "t[#t+1]={x+10,40,z,1,1} t[#t+1]={x,40,z,0,1} end "
            "obj.drawpoly(t,4,.75)")


POLYGONS = CASES[20:28] + [
    "obj.drawpoly({{-80,-50,0,.6,.1,.1,.6},{80,-50,0,.1,.6,.1,.7},{60,50,0,.1,.1,.7,.8}},3,.78)",
    "obj.drawpoly({{-80,-50,-30,0,0},{80,-50,20,1,0},{80,50,10,1,1},{-80,50,0,0,1}},4,.8)",
    "obj.draw(-30,0,50) "+CASES[20], CASES[20]+" obj.draw(-30,0,50)",
    depth_strips(16), depth_strips(17),
    depth_strips(4)+" obj.draw(-36,2,30,.8,.5)",
    depth_strips(4)+" obj.draw(-36,2,-30,.8,.5)",
]


def options():
    # Keep a small visible reference in the two deliberately culled frames.
    for name, body in option_cases():
        if name.startswith("cull"):
            yield "obj.draw(-95,10,0,.55,.7) "+body
        elif "sampler" in body or name.startswith(("row_", "v_")):
            yield body


def fixture(active, cases, moving, group='', blend='通常'):
    text = project(False)
    head, body = text.split('[0]\n')
    layer = 2 if group else 1
    body = body.replace('layer=0', f'layer={layer}').replace('[0.', f'[{layer}.')
    body = body.replace('合成モード=通常', '合成モード='+blend)
    camera = example('Camera-Pair').split('[2]\n')[1].replace('[2.0]', '[0.0]').replace('layer=1', 'layer=0')
    if not moving:
        camera = camera.replace('X=-450.00,450.00,直線移動,0', 'X=0').replace('Y=-120.00', 'Y=0')
    control = ('[1]\nlayer=1\nframe=0,179\n[1.0]\neffect.name=グループ制御\n対象レイヤー数=1\n'+group+'\n'
               if group else '')
    text = head+'[0]\n'+camera.rstrip()+'\n'+control+f'[{layer}]\n'+body
    text = re.sub(r'(?m)^frame=0,\d+', f'frame=0,{len(cases)-1}', text)
    cmd = (facade() if active else '')+' assert(obj.getoption("camera_mode")==1) '
    for i, case in enumerate(cases):
        cmd += ('if' if i==0 else 'elseif')+f' obj.frame=={i} then {case} '
        if active:
            calls = case.count('obj.draw') + case.count('render.instances(') + case.count('render.drawpoly(')
            cmd += f"assert(commits=={calls}) "
    return re.sub(r'(?m)^スクリプト=.*$', lambda _: 'スクリプト='+cmd+'end', text)


def verify(folder, cases, moving=True, **opts):
    check_profile(folder)
    stats = []
    with tempfile.TemporaryFile(dir=folder) as ref:
        hashes, host = capture(folder, fixture(False, cases, moving, **opts), len(cases), 0,
                               expected_scripts=0, inspect_frame=lambda _, block: ref.write(block))
        if len(set(hashes)) < min(3, len(cases)):
            raise RuntimeError('No motion in reference')
        ref.seek(0)

        def compare(i, block):
            a = np.frombuffer(ref.read(len(block)), 'u1')
            b = np.frombuffer(block, 'u1')
            d = np.abs(np.subtract(a, b, dtype=np.int16)).reshape(-1, 3)
            stats.append((int(d.max()), int((d > 1).any(axis=1).sum())))

        _, bound = capture(folder, fixture(True, cases, moving, **opts), len(cases), 0,
                           expected_scripts=sum(c.count('obj.draw') for c in cases), inspect_frame=compare)
    print(dict(moving=moving, host=host, bound=bound, exact=stats.count((0, 0)),
               peak=max(s[0] for s in stats), over_one=sum(s[1] for s in stats)), flush=True)
    errors = {i: row for i, row in enumerate(stats) if row[0] > 1}
    if errors:
        raise RuntimeError(errors)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path)
    profile = parser.parse_args().profile
    for move in (False, True):
        verify(profile, POLYGONS + list(options()) + IMAGES, move)
        verify(profile, POLYGONS + IMAGES, move, group="X=35\nY=-9\n拡大率=89\nZ軸回転=19")
