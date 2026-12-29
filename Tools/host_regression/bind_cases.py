"""Compare unmodified Script2 calls on a local binding and the original object."""
import argparse
import json
from pathlib import Path
import re
import tempfile

import numpy as np

from effect_cases import bridge
from sprite_cases import END, project
from standard_output import DOCS, capture, check_profile


CASES = [
    "obj.draw()", "obj.draw(5,-15,0,1,.75)", "obj.draw(.1,.6,0,1,.7)",
    "obj.draw(2,-1,0,.6,.8)", "obj.draw(19.2,-3.75,0,.2,1)",
    "obj.draw(41,42,0,1.3,.4)", "obj.draw(12,4,37,1,1)",
    "obj.draw(20,6,-110,1.4,.45)", "obj.draw(20,6,0,1,.4,0,0,30)",
    "obj.draw(20,6,0,1,.4,0,0,-30)", "obj.draw(20,6,0,1,.4,0,0,150)",
    "obj.ox=6 obj.oy=26 obj.alpha=.35 obj.zoom=.45 obj.rz=35 obj.draw()",
    "obj.cx=40 obj.cy=75 obj.draw()", "obj.alpha=.7 obj.draw()",
    "obj.draw(0,0,0,1,1,25,0)", "obj.draw(0,0,0,1,1,0,-70)",
    "obj.draw(0,0,0,1,1,38,-60,35)", "obj.draw(40,22,0,1,.7,24,-60,24)",
    "obj.draw(80,-16,60,1.5,.5,0,-30,45)", "obj.draw(30,20,-145,.6,1,45,-25)",
    "obj.drawpoly({{-80,-50,0,0,0},{80,-50,0,1,0},{80,50,0,1,1},{-80,50,0,0,1}},4,.8)",
    "obj.drawpoly({{-60,-40,0,0,0},{60,-40,0,1,0},{60,40,0,1,1}},3,.9)",
    "obj.drawpoly({{-80,-50,0,0,0},{80,-50,0,1,0},{80,50,0,1,1},{-80,50,0,0,1}})",
    "obj.drawpoly({{-80,-50,0,0,0},{80,-50,0,1,0},{80,50,0,1,1},{-80,50,0,0,1}},4)",
    "obj.drawpoly({{-80,-50,0,80,-50,0,80,50,0,-80,50,0,0,0,obj.w,0,obj.w,obj.h,0,obj.h}},.7)",
    "obj.drawpoly(-80,-50,0,80,-50,0,80,50,0,-80,50,0,0,0,obj.w,0,obj.w,obj.h,0,obj.h,.7)",
    "obj.drawpoly(-80,-50,0,80,-50,0,80,50,0,-80,50,0,0,0,obj.w,0,obj.w,obj.h,0,obj.h)",
    "obj.drawpoly(-80,-50,0,80,-50,0,80,50,0,-80,50,0)",
    "obj.effect('単色化','色',0x1188ff) obj.draw()",
    "obj.effect('ぼかし','範囲',18) obj.draw()",
    "obj.draw(-8,6) obj.draw(45,2,0,1,.5)",
]


def facade():
    # Inline the very same script sections into the QA project. Never install
    # a new module or depend on a previously approved copy of aul2box.lua.
    library = (DOCS.parents[1] / 'Script' / 'aul2box.lua').read_text(encoding='utf-8')
    start = library.index('    function render.quads(')
    end = library.index('    -- Track only the clock.', start)
    code = ' '.join(line.partition('--')[0].strip() for line in library[start:end].splitlines())
    return (bridge().replace('function B.unbind(o) return o end ', '') +
            'local math_floor,setmt=math.floor,setmetatable render.begin=function() end ' +
            code + ' local original=obj local obj=B.bind(obj) assert(B.unbind(obj)==original) ')


def fixture(native, present=False):
    size = len(CASES)
    text = re.sub(r'(?m)^frame=0,\d+', f'frame=0,{size*2-1}', project(False))
    text = text.replace('図形の種類=円', '図形の種類=四角形').replace('縦横比=0.00', '縦横比=35.00')
    cmd = facade() if native else ''
    cmd += (f"local i=obj.frame%{size} local odd=obj.frame>={size} "
            "obj.setoption('drawtarget','tempbuffer',odd and 623 or 640,odd and 355 or 360) ")
    cmd += ' '.join(f'{"if" if i==0 else "elseif"} i=={i} then {body}'
                    for i, body in enumerate(CASES)) + ' end ' + END
    if native:
        # A difference of zero alone would also pass on a silent fallback.
        cmd += f" assert(commits==(i>={size-3} and 2 or 1))"
        if present:
            cmd += " obj.effect('GfxCore::Dispatch','token_str','present@'..string.format('%.0f',obj.effect_id))"
    return re.sub(r'(?m)^スクリプト=.*$', lambda _: 'スクリプト='+cmd, text)


def exedit_fixture(native, present):
    # Reuse real script bodies in Script Control without adding a new bundle
    # to the approved host. Substitute only controls and the binding prelude.
    root = DOCS.parents[1] / 'Script' / '[ExEdit_Plus]'
    def section(ext, title, values):
        src = (root / f'@ExEdit_Plus.{ext}').read_text(encoding='utf-8-sig')
        body, = [a for a in re.split('(?m)^@', src)[1:] if a.partition('\n')[0] == title]
        code = body.split('_ablib.bind(obj) or obj', 1)[1]
        for i, value in enumerate(values):
            code = code.replace(f'obj.track{i}', f'({value})')
        code = code.replace('obj.check0', 'false')
        return ' '.join(line.partition('--')[0].strip() for line in code.splitlines())
    rays = section('obj2', '集中線', [40, 25, '40+obj.frame*18'])
    fan = section('obj2', '扇型', ['obj.frame*45-150', 0, 160, 2000])
    enter = section('anm2', '画面外から登場', [.4, 90, 1])
    cmd = facade() if native else ''
    cmd += (' local ease_mode,color=0,0xffffff if obj.frame<4 then ' + rays +
            ' elseif obj.frame<8 then ' + fan + ' else ' + enter + ' end ')
    if native:
        cmd += ' assert(commits==(obj.frame<4 and 3 or obj.frame<8 and 2 or 1)) '
        if present:
            cmd += "obj.effect('GfxCore::Dispatch','token_str','present@'..string.format('%.0f',obj.effect_id))"
    text = re.sub(r'(?m)^frame=0,\d+', 'frame=0,11', project(False))
    return re.sub(r'(?m)^スクリプト=.*$', lambda _: 'スクリプト='+cmd, text)


def verify(folder, present, exedit=False):
    check_profile(folder)
    count = 12 if exedit else 2 * len(CASES)
    build = exedit_fixture if exedit else fixture
    peaks, changed = [], []
    with tempfile.TemporaryFile(dir=folder) as reference:
        def compare(i, b):
            a = np.frombuffer(reference.read(len(b)), dtype='u1')
            d = np.abs(np.subtract(a, np.frombuffer(b, dtype='u1'), dtype=np.int16)).reshape(-1, 3)
            peaks.append(int(d.max()))
            changed.append(int(d.any(axis=1).sum()))

        hashes, host = capture(folder, build(False, False), count, 0, expected_scripts=0,
                               inspect_frame=lambda i, b: reference.write(b))
        if exedit and len(set(hashes)) < 10:
            raise RuntimeError("Missing source variation in ExEdit controls")
        reference.seek(0)
        _, bound = capture(folder, build(True, present), count, 0, inspect_frame=compare,
                           expected_scripts=count if present else 0)
    print(json.dumps(dict(host=host, bound=bound, peak=max(peaks), changed=sum(changed),
                          mismatches={i: v for i, v in enumerate(peaks) if v})))
    if max(peaks) > 1:
        raise RuntimeError("Local Script2 binding changed the rendered result")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, required=True)
    parser.add_argument("--present", action="store_true")
    parser.add_argument("--exedit", action="store_true")
    args = parser.parse_args()
    verify(args.profile.absolute(), args.present, args.exedit)
