"""Exercise the flare object in isolated AviUtl2, using inline controls and the installed GPU kernel."""
import argparse
import re
from pathlib import Path

import numpy as np

from effect_cases import bridge
from random_raster_cases import project
from standard_output import capture

PACK = Path(__file__).resolve().parents[2] / 'Script/[Aul2Box_Pack]'


def compact(code):
    return ' '.join(s.partition('--')[0].strip() for s in code.splitlines())


def consumer(**changes):
    # Inline controls have no package loader. Use the working tree's dispatch
    # implementation and check that an actual native dispatch was acknowledged.
    core = (PACK.parent / 'aul2box.lua').read_text('utf-8-sig')
    kernel = (core[core.index('    local samplers={clip='):core.index('    -- Opt-in for procedurally')] +
              core[core.index('    function render.pixel(host'):core.index('    -- Explicit last write')])
    code = (PACK / '@Aul2Box_GFX.obj2').read_text('utf-8-sig').split('\n@レンズフレア光源\n')[1].split('\n@', 1)[0]
    code = re.sub(r'--\[\[pixelshader@.*?\]\]', '', code, flags=re.S)
    defaults = {'lf_file': '""'}
    for kind, key, values in re.findall(r'(?m)^--(select|track|check|color)@(\w+):(.+)$', code):
        if kind == 'select':
            defaults[key] = values.partition('=')[2].partition(',')[0]
        else:
            defaults[key] = values.split(',')[3 if kind == 'track' else 1]
    assert set(changes) <= set(defaults)
    defaults.update(changes)
    head = 'local '+','.join(defaults)+'='+','.join(map(str, defaults.values()))+' '
    return (head + bridge() + ' ' + compact(kernel) + ' B.render=render local function require() return B end ' +
            compact(code) +
            ' if commits~=1 then obj.clearbuffer("object",640,360,0xff00ff) end')


def producer():
    text = (PACK / '@Aul2Box_Light.anm2').read_text('utf-8-sig')
    start = text.index('local function publish_flare_light')
    end = text.index('\nif l3_action == 1', start)
    return compact(text[start:end] + """
        local k=({0,1,2,2,2,0,0,2})[obj.frame+1]
        local lamp={kind=k,x=145,y=-62,z=0,dx=0,dy=0,dz=-1,
          r=1,g=.25,b=.05,intensity=1,cone_deg=120,softness=.1,
          multi_ray=obj.frame==3,rays=14,rainbow=true,timeline=obj.frame}
        if obj.frame==4 then lamp.dz=1 end
        if obj.frame==7 then lamp.cone_deg=100 end
        if obj.frame~=6 then publish_flare_light(1,lamp) end
        if obj.frame==5 then publish_flare_light(1,nil) end
        obj.alpha=0
        """)


def scene(code, lights, script=False):
    n = len(lights)
    head, card = project(code, n).split('[0]\n')
    blocks = [head]
    def add(layer, start, end, content):
        i = len(blocks)-1
        blocks.append(f'[{i}]\nlayer={layer}\nframe={start},{end}\n' + content.replace('[0.', f'[{i}.'))

    def shape(text):
        return text.split(f'frame=0,{n-1}\n', 1)[1]

    # A background allows the capture guard to reject a missing frame even
    # when the correct foreground is entirely transparent.
    add(0, 0, n-1, shape(project("obj.clearbuffer('object',640,360,0x101010)", n)))
    add(1, 0, n-1, '[0.0]\neffect.name=カメラ制御\nX=-300.00\nY=0.00\nZ=-400.00\n'
        '目標X=0.00\n目標Y=0.00\n目標Z=0.00\n傾き=22.00\n視野角=45.00\n対象レイヤー数=2\n')
    if script:
        add(2, 0, n-1, shape(project(producer(), n)))
    else:
        for i, (kind, x, y, z, facing) in enumerate(lights):
            if not kind:
                continue
            tx, ty, tz = (-300, 0, -400) if facing else (2*x+300, 2*y, 2*z+400)
            add(2, i, i, f'[0.0]\neffect.name=Mesh3D Scene Light\nLight Type={kind}\n'
                f'Light X={x}\nLight Y={y}\nLight Z={z}\nAim X={tx}\nAim Y={ty}\nAim Z={tz}\n'
                'Light Power=1\nLight Color=ff400d\nEmitter Width=128\nEmitter Height=72\n')
    add(3, 0, n-1, shape(card))
    return ''.join(blocks)


def run(folder):
    def render(text, n, half=False):
        result = []
        def inspect(i, data):
            if half:
                image = np.frombuffer(data, '<f2').reshape(360, 640, 4)
                assert np.isfinite(image).all() and 0 <= image[..., 3].min() <= image[..., 3].max() <= 1
            else:
                image = np.frombuffer(data, 'u1').reshape(360, 640, 3)[::-1]
                assert not np.array_equal(image[180, 320], [255, 0, 255]), f'GPU dispatch rejected at {i}'
            result.append(image.copy())
        _, stats = capture(folder, text, n, 0, hf64=half, inspect_frame=inspect)
        print(stats, flush=True)
        return result

    modes = [0, 1, 2, 3, *range(5, 14)]
    style = '({' + ','.join(map(str, modes)) + '})[obj.frame+1]'
    looks = render(project(consumer(lf_style=style, lf_handles=0), len(modes)), len(modes), True)
    assert len({image.tobytes() for image in looks}) == len(modes)
    for mode, image in zip(modes, looks):
        alpha = image[..., 3]
        assert alpha.min() < .1 and alpha.max() > .01 and np.any((alpha > 0) & (alpha < 1)), mode
    assert looks[0][..., :3].max() > 1

    lights = [(kind, 145, -62, 0, True) for kind in ('Point','Spot','Rectangle','Directional')]
    lights.extend([('Directional',145,-62,0,True), ('Point',-600,0,-800,True),
                   ('Spot',145,-62,0,False), ('Rectangle',145,-62,0,False),
                   ('Directional',145,-62,0,False), (None,0,0,0,True)])
    marker = render(scene("obj.clearbuffer('object',16,16,0xffffff) obj.ox=145 obj.oy=-62", lights[:1]), 1)[0]
    def center(image):
        y, x = np.where(image.min(axis=2) > 210)
        if not x.size:
            raise ValueError('No bright center')
        return np.array([x.mean(), y.mean()])
    reference = center(marker)
    mesh = render(scene(consumer(lf_src=2, lf_layer=3, lf_style=5, lf_handles=0,
                                 lf_sun='obj.frame~=4'), lights), len(lights))
    assert all((f == 16).all() for f in mesh[4:]), 'Off-axis, missing or rear source leaked'
    assert np.abs(mesh[0].astype('i2') - mesh[1]).max() <= 1
    assert mesh[2].sum() > mesh[0].sum()
    for image in mesh[:4]:
        err = np.linalg.norm(center(image)-reference)
        print('center', center(image), 'host', reference, 'distance', round(err, 4))
        assert err < 1.0
    slots = render(scene(consumer(lf_src=1, lf_style=0, lf_handles=0, lf_sun=1, lf_speed=0),
                         [None]*8, script=True), 8)
    assert all((f == 16).all() for f in slots[4:7]), 'Disabled or stale slot'
    assert all(f.max() == 255 for f in slots[:4])
    assert not np.array_equal(slots[2], slots[3]), 'Multi-ray override did not reach the GPU'
    assert np.array_equal(slots[0], slots[2]), 'In-cone light not at full power'
    assert 16 < slots[7].max() < slots[2].max(), 'Expected partial visibility in the feather'
    print('Passed 13 RGBA16F styles, host marker, 10 Mesh3D and 8 script light frames')


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--profile', required=True, type=Path)
    run(parser.parse_args().profile)
