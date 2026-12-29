"""Export paired Script2 blend cases through the real host. No project installation."""
import argparse
from pathlib import Path
import re
import tempfile

import numpy as np

from bind_cases import facade
from sprite_cases import END, project
from standard_output import capture, check_profile

MODES = "none add sub mul screen overlay light dark brightness chroma shadow light_dark diff".split()
ROW = "-65,-85,0,70,-50,0,80,50,0,-80,50,0,1,0,0,.7,0,1,0,.5,0,0,1,1,1,1,1,.1"
TRI = "{-65,-85,0,1,0,0,.7},{70,-50,0,0,1,0,.5},{80,50,0,0,0,1,1}"
BODIES = [
    "obj.draw(28,8,0,.8,.67,0,0,12)",
    "obj.drawpoly({"+TRI+"},3,.8)",
    "obj.drawpoly({{"+ROW+"}},.8)",
    "obj.drawpoly({"+TRI+",{-85,-60,0,.3,.8,0,.6},{50,-50,0,0,1,1,.8},{40,70,0,.9,0,1,.8}},3,.8)",
    "obj.drawpoly({{-80,-50,0,0,0},{80,-50,0,1,0},{80,50,0,1,1},{-80,50,0,0,1}},4,.8)",
]


def fixture(active, temp, modes, post):
    count = len(modes)*len(BODIES)
    text = re.sub(r'(?m)^frame=0,\d+', f'frame=0,{count-1}', project(False))
    text = text.replace('図形の種類=円', '図形の種類=四角形').replace('縦横比=0.00', '縦横比=35.00')
    if post:
        text = text.replace('[0.2]', '[0.2]\neffect.name=ぼかし\n範囲=20\n[0.3]')
    cmd = facade() if active else ''
    if temp:
        cmd += " obj.setoption('drawtarget','tempbuffer',640,360) "
    cmd += (f" local modes={{ {','.join(map(repr,modes))} }} local k=obj.frame%{len(BODIES)} "
            "obj.draw(0,0,0,1,.57) obj.effect('単色化','色',0xe05758) "
            f"obj.setoption('blend',modes[math.floor(obj.frame/{len(BODIES)})+1]) ")
    cmd += ' '.join(f'{"if" if i==0 else "elseif"} k=={i} then {body}'
                    for i, body in enumerate(BODIES)) + " end obj.setoption('blend','none') "
    if temp:
        cmd += END
    if active:
        cmd += " assert(commits==3) "
        if temp:
            cmd += " obj.effect('GfxCore::Dispatch','token_str','present@'..string.format('%.0f',obj.effect_id))"
    return re.sub(r'(?m)^スクリプト=.*$', lambda _: 'スクリプト='+cmd, text)


def verify(folder, temp=False, post=False):
    check_profile(folder)
    modes = MODES + (['rgba_add','alpha_add','alpha_max','alpha_sub','alpha_add2'] if temp else [])
    count = len(modes)*len(BODIES)
    stats = []
    with tempfile.TemporaryFile(dir=folder) as ref:
        hashes, host = capture(folder, fixture(False, temp, modes, post), count, 0, expected_scripts=0,
                               inspect_frame=lambda _, block: ref.write(block))
        if len(set(hashes)) < 12:
            raise RuntimeError("Blend control did not run")
        ref.seek(0)

        def compare(i, block):
            a = np.frombuffer(ref.read(len(block)), 'u1')
            b = np.frombuffer(block, 'u1')
            d = np.abs(np.subtract(a, b, dtype=np.int16)).reshape(-1, 3)
            stats.append((int(d.max()), int((d > 1).any(axis=1).sum())))

        _, bound = capture(folder, fixture(True, temp, modes, post), count, 0,
                           expected_scripts=count*(1 if temp else 2), inspect_frame=compare)
    print(dict(temp=temp, post=post, host=host, bound=bound, exact=stats.count((0,0)),
               peak=max(s[0] for s in stats), over_one=sum(s[1] for s in stats)), flush=True)
    for i, mode in enumerate(modes):
        row = stats[i*len(BODIES):(i+1)*len(BODIES)]
        if max(r[0] for r in row)>1:
            print(mode, row, flush=True)
    if any(peak>1 for peak,_ in stats):
        raise RuntimeError("Sprite blend diverged from the host")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path)
    args = parser.parse_args()
    for offscreen, mid_chain in ((False, False), (True, False), (False, True)):
        verify(args.profile.absolute(), offscreen, mid_chain)
