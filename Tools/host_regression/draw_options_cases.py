"""Check explicit Script2 face, sampler and flat output state against AviUtl2."""
import argparse
from pathlib import Path
import re
import tempfile

import numpy as np

from bind_cases import facade
from sprite_cases import END, project
from standard_output import capture, check_profile

QUAD = "{{-90,-64,0,0,0},{90,-64,0,1,0},{90,64,0,1,1},{-90,64,0,0,1}}"
OUTSIDE = "{{-92,-69,0,-.43,-.2},{88,-59,0,2.11,-.2},{78,74,0,2.11,1.4},{-90,70,0,-.43,1.4}}"
REVERSE = "{{-90,-64,0,0,0},{-90,64,0,0,1},{90,64,0,1,1},{90,-64,0,1,0}}"
XYZ = "-90,-64,0,90,-64,0,90,64,0,-90,64,0"
UV = "0,0,obj.w,0,obj.w,obj.h,0,obj.h"
COLOR = ".7,.1,.2,.5,.1,.75,0,.8,.1,0,.3,.9,1,.5,.1,.5"
SAMPLES = ['clip','clamp','loop','mirror','dot']


def cases():
    data = []
    for sampler in SAMPLES:
        start = "obj.setoption('sampler','"+sampler+"') "
        for name,draw in [
                ('zoom','obj.draw(7.15,1,0,1.15,.75,0,0,17)'),
                ('shrink','obj.draw(-22,16,0,.43,.86,15,0,43)'),
                ('uv','obj.drawpoly('+OUTSIDE+',4,.85)'),
                ('quad','obj.drawpoly('+QUAD+',4,.85)')]:
            data.append((sampler+'-'+name, start+draw+" obj.setoption('sampler')"))
    for n,draw in enumerate(['obj.draw(3,2,0,.85,.8,0,30,17)', 'obj.draw(3,2,0,.85,.8,0,150,17)',
                             'obj.drawpoly('+QUAD+')', 'obj.drawpoly('+REVERSE+')']):
        data.append(('cull'+str(n),"obj.setoption('culling',1) "+draw+" obj.setoption('culling',0)"))
    for i in (1,2,3):
        data.append(('billboard'+str(i), f"obj.setoption('billboard',{i}) obj.draw(4,3,0,1,.9,37,52,17)"))
    for z in (-1,1):
        normal = f",0,0,{z}"
        for k,payload in [('row_uv',UV),('row_color',COLOR)]:
            data.append((k+str(z), "obj.drawpoly({{"+XYZ+","+payload+normal*4+"}},.86)"))
        textured = QUAD.replace("},",normal+"},").replace("}}",normal+"}}")
        data.append(('v_uv'+str(z),'obj.drawpoly('+textured+',4,.86)'))
        data.append(('v_color'+str(z),"obj.drawpoly({{-80,-50,0,.6,.1,.1,.6"+normal+"},"
                     "{80,-50,0,.1,.6,.1,.7"+normal+"},{60,50,0,.1,.1,.7,.8"+normal+"}},3,.78)"))
    for m in ('none','add','screen','overlay','diff'):
        for force in ('',",'force'"):
            data.append((m+force, "obj.setoption('blend','"+m+"'"+force+") obj.draw(59,0,0,.87,.6,0,0,15)"))
    return data


def fixture(active, items, temp=False, group='', blend='通常', outer=''):
    text = re.sub(r'(?m)^frame=0,\d+', f'frame=0,{len(items)-1}', project(False))
    if group:
        head,body = text.split('[0]\n')
        text = (head+f'[0]\nlayer=0\nframe=0,{len(items)-1}\n[0.0]\neffect.name=グループ制御\n'
                '対象レイヤー数=1\n'+group+'\n[1]\n'+body.replace('layer=0','layer=1').replace('[0.', '[1.'))
    if outer:
        assert group
        head, body = text.split('[0]\n')
        body = body.replace('\n[1.', '\n[2.').replace('\n[1]', '\n[2]').replace('\n[0.', '\n[1.')
        body = re.sub(r'(?m)^layer=(\d+)', lambda m: 'layer='+str(int(m[1])+1), body)
        text = (head + f'[0]\nlayer=0\nframe=0,{len(items)-1}\n[0.0]\neffect.name=グループ制御\n'
                '対象レイヤー数=2\n' + outer + '\n[1]\n' + body)
    text = text.replace('合成モード=通常','合成モード='+blend)
    cmd = facade() if active else ''
    if temp:
        cmd += " obj.setoption('drawtarget','tempbuffer',640,360) "
    cmd += ' obj.draw(-50,0,0,.85,.58) '
    cmd += ' '.join(f'{"if" if i==0 else "elseif"} obj.frame=={i} then {body}'
                    for i,(_,body) in enumerate(items)) + " end obj.setoption('blend','none') "
    if temp:
        cmd += END
    if active:
        cmd += " assert(commits==2) "
        if temp:
            cmd += " obj.effect('GfxCore::Dispatch','token_str','present@'..string.format('%.0f',obj.effect_id))"
    return re.sub(r'(?m)^スクリプト=.*$', lambda _: 'スクリプト='+cmd, text)


PRESETS = [
    ('direct', {}),
    ('temporary', dict(temp=True)),
    ('roll', dict(group="X=30\nY=-12\n拡大率=86\nZ軸回転=21")),
    ('add', dict(blend="加算")),
    ('pitch', dict(group="X=30\nY=10\nZ=90\nX軸回転=28\nY軸回転=-19\nZ軸回転=21")),
    ('tilted', dict(group="X軸回転=28\nY軸回転=-19\nZ軸回転=21")),
    ('depth', dict(group="X=45\nY=80\nZ=175")),
    ('placed', dict(group="X=45\nY=80\nZ=175", placed=True)),
    ('rotated', dict(group="X=30\nY=10\nZ=90\nX軸回転=28\nY軸回転=-19\nZ軸回転=21", placed=True)),
    ('identity', dict(group="X=0", placed=True)),
    ('scale', dict(group="拡大率=76")),
    ('alpha', dict(group="透明度=28\nZ軸回転=56")),
]


for idx in (2, 4, 7, 8):
    name, params = PRESETS[idx]
    outer = ("X=35\nY=-24" if idx in (2, 4) else
             "X=-80.00,78.00,直線移動,0\nY=50.00,-35.00,直線移動,0")
    PRESETS.append(('nested-'+name, dict(params, outer=outer+"\nZ=62\nY軸回転=-14\nZ軸回転=21")))


def sequence(active, probes, items):
    # Reuse one editor startup for adjacent independent controls. Every
    # section sees its own local frame counter and starts at a fresh object.
    combined = ''
    start = index = 0
    for _, probe in probes:
        opts = probe.copy()
        placed = opts.pop('placed', False)
        text = fixture(active, items, **opts)
        if placed:
            for key, val in (("X", 54), ("Y", -32), ("Z", 75)):
                text = re.sub(rf'(?m)^{key}=0\.00$', f'{key}={val}.00', text)
        offset = text.index('[0]\n')
        if not combined:
            combined = text[:offset]
        body = re.sub(r'(?m)^\[(\d+)([.\]])', lambda m: '['+str(index + int(m[1]))+m[2], text[offset:])
        index += 1 + int('group' in opts) + int('outer' in opts)
        body = re.sub(r'(?m)^frame=0,\d+', f'frame={start},{start + len(items) - 1}', body)
        start += len(items)
        combined += body.rstrip() + '\n'
    return combined


def verify(folder, probes):
    check_profile(folder)
    items = cases()
    count = len(items)
    frames = count * len(probes)
    draws = count * sum(1 if p.get('temp') else 2 for _, p in probes)
    stats = []
    with tempfile.TemporaryFile(dir=folder) as ref:
        hashes, host = capture(folder, sequence(False, probes, items), frames, 0, expected_scripts=0,
                               inspect_frame=lambda _, block: ref.write(block))
        for i, (label, _) in enumerate(probes):
            if len(set(hashes[i*count:(i+1)*count])) < 9:
                raise RuntimeError(f"Reference {label} did not run")
        ref.seek(0)

        def compare(i, block):
            a = np.frombuffer(ref.read(len(block)), 'u1')
            b = np.frombuffer(block, 'u1')
            d = np.abs(np.subtract(a, b, dtype=np.int16)).reshape(-1, 3)
            stats.append((int(d.max()), int((d > 1).any(axis=1).sum())))

        _, bound = capture(folder, sequence(True, probes, items), frames, 0,
                           expected_scripts=draws, inspect_frame=compare)
    print(dict(probes=[key for key, _ in probes], host=host, bound=bound, exact=stats.count((0, 0)),
               peak=max(s[0] for s in stats), over_one=sum(s[1] for s in stats)), flush=True)
    errors = {(probes[i//count][0], items[i%count][0]): s for i, s in enumerate(stats) if s[0] > 1}
    if errors:
        raise RuntimeError(errors)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path)
    args = parser.parse_args()
    for offset in range(0, len(PRESETS), 4):
        verify(args.profile.absolute(), PRESETS[offset:offset+4])
