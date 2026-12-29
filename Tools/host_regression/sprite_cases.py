"""Exercise offscreen sprites and framebuffer meshes on an isolated AviUtl2 installation."""
import argparse
import json
from pathlib import Path
import tempfile

import numpy as np

from layer_cases import example
from standard_output import DOCS, capture, check_profile

COUNT = 77
# Fixed, overlapping and non-axis-aligned quads. Preserve the exact submission
# order in the reference, including sub-rects and partial opacity.
GEOMETRY = """
local f=obj.frame%12
local mode=9+math.floor(obj.frame/12)
local arity=(mode==11 or mode==12) and 3 or 4
local w,h=640,360
if mode<13 and f%3==2 then w,h=621,339 end
obj.setoption('drawtarget','tempbuffer',w,h)
if mode<13 and f%3==2 then obj.draw(0,0,0,1.3,0.4) end
local verts,opacity={},{}
for i=1,((f==0 or mode>=13) and 1 or f*3+1) do
    local angle=i*.91+f*.13
    local x,y,z=96*math.cos(angle),45*math.sin(angle),f==0 and 0 or (i%4-2)*66
    local a,b,c,d=math.cos(angle)*50,math.sin(angle)*50,-math.sin(angle)*24,math.cos(angle)*24
    local u,v=0,1
    if f>6 then u,v=.125,.875 end
    local alpha=(i%5+1)*.2
    if mode>=13 then
        local sizes={480,300,220,200,196,192,176,140,120,100,80,60,40,32,24,16,12}
        local widths={400,80,220,300,234,231,226,223,216,36,8,6}
        local heights={80,400,300,220,234,231,226,223,216,12,8,6}
        local hw=(sizes[obj.frame-47] or widths[obj.frame-64])*.5
        local hh=(sizes[obj.frame-47] or heights[obj.frame-64])*.5
        x,y,z,alpha,u,v=0,0,0,1,0,1
        a,b=math.cos(.21)*hw,math.sin(.21)*hw
        c,d=-math.sin(.21)*hh,math.cos(.21)*hh
    end
    local quad={{x-a-c,y-b-d,z-9,u,0},{x+a-c,y+b-d,z+9,v,0},
                {x+a+c,y+b+d,z+9,v,1},{x-a+c,y-b+d,z-9,u,1}}
    if arity==3 then quad[4]=nil end
    opacity[i]=alpha
    for j=1,arity do
        local q=quad[j]
        if mode>=13 then q[3]=0 end
        if mode==10 or mode==11 then
            local opacity_v=j*.21
            quad[j]={q[1],q[2],q[3],opacity_v*.4,opacity_v*.9,opacity_v*(i%3)*.35,opacity_v}
        end
        verts[#verts+1]=quad[j]
    end
    DRAW_REFERENCE
end
"""
# Alternate opacity for every quad. The reference cannot merge consecutive
# drawpoly calls in this case. Exercise the full vertex budget of one upload.
DENSE = """
local f=obj.frame local arity=4
local counts={1,16,128,1024,4096}
local verts,opacity={},{}
obj.setoption('drawtarget','tempbuffer',640,360)
for i=1,counts[f+1] do
    local x,y=(i-1)%64*10-315,math.floor((i-1)/64)*5-157
    local alpha=(1+i%5)*.2
    local quad={{x-4,y-2,0,0,0},{x+4,y-2,0,1,0},{x+4,y+2,0,1,1},{x-4,y+2,0,0,1}}
    opacity[i]=alpha
    for j=1,4 do verts[#verts+1]=quad[j] end
    DRAW_REFERENCE
end
"""
END = "obj.copybuffer('object','tempbuffer') obj.setoption('drawtarget','framebuffer')"


def project(gpu, sdk=False, dense=False):
    count = 5 if dense else COUNT
    geometry = DENSE if dense else GEOMETRY
    s = example('Builtin-Group').split('[1]\n')[0].replace('0,179', f'0,{count-1}')
    s = s.replace('layer=1','layer=0').replace('X=-70.00','X=0.00').replace('Z軸回転=12.00','Z軸回転=0.00')
    s = s.replace('effect.name=図形\n図形の種類=四角形', 'effect.name=図形\n図形の種類=円')
    if dense:
        s = s.replace('サイズ=196','サイズ=16')
    if gpu:
        library = (DOCS.parents[1] / 'Script' / 'aul2box.lua').read_text(encoding='utf-8')
        start = library.index('    function render.quads(')
        end = library.index('    -- Local Script2 facade.', start)
        code = ' '.join(line.partition('--')[0].strip() for line in library[start:end].splitlines())
        cmd = ("local g=obj.module('GfxCore_GPU') local raw_type,math_floor,setmt=type,math.floor,setmetatable "
               "local render={begin=function() end} local function resolve() return g end "
               "function render.submit(o,k,m,t) o.effect('GfxCore::Dispatch','token',t,'token_str',tostring(t)) "
               "return m.dispatch_status(t)==1 end " + code + ' ' + geometry.replace('DRAW_REFERENCE', '') +
               "local before=g.get_capabilities().sprite_draws local ok=render.sprites(obj,verts,opacity,arity) "
               + END + " if ok and g.get_capabilities().sprite_draws==before+1 then "
               "obj.effect('GfxCore::Dispatch','token_str','present@'..string.format('%.0f',obj.effect_id)) end")
        if sdk:
            # Force the native bridge to request the SDK renderer even when the
            # GPU accepts this texture. A second alpha multiplication is visible.
            key = 'render.quads(o,mode,packed,w,h)'
            if key not in cmd:
                raise RuntimeError('Could not select SDK renderer')
            cmd = cmd.replace(key, 'render.quads(o,mode,packed,w,h,1)')
            cmd = cmd.replace('sprite_draws', 'sprite_fallbacks')
    else:
        cmd = geometry.replace('DRAW_REFERENCE', 'obj.drawpoly(quad,arity,alpha)') + ' ' + END
    cmd = ' '.join(cmd.splitlines())
    return s.replace('[0.1]', f'[0.1]\neffect.name=スクリプト制御\nスクリプト={cmd}\n[0.2]')


MESH_FRAMES = 60


def mesh_project(gpu, compact=False):
    """Use the XPBD draw loop on deterministic 64x64 samples without loading a physics plugin."""
    # bind_cases imports project() from this module. Resolve its shared facade
    # here so other fixtures can import sprite_cases without a circular import.
    from bind_cases import facade

    path = DOCS.parents[1] / 'Script' / '[Aul2Box_Pack]' / '@Aul2Box_Physics2D.anm2'
    script = path.read_text(encoding='utf-8')
    start = script.index('    local verts = {}\n    local function get_v(ix, iy)')
    end = script.index('\n    return', start)
    draw = ' '.join(line.partition('--')[0].strip() for line in script[start:end].splitlines())
    # Full XYZ input exercises the native-simulation branch, with a flat first
    # frame and 59 moving surfaces. Preserve the normal framebuffer target.
    geometry = """
        local nx,ny,hh,phys_mode,cloth_pos=64,64,126,1,{}
        local f=3*math.sin(obj.frame*.13)
        for iy=0,63 do
            for ix=0,63 do
                local k=(iy*64+ix)*3
                local wave=f*math.sin(ix*.13+f*.61+iy*.09)
                cloth_pos[k+1]=ix*8-252+wave*4
                cloth_pos[k+2]=iy*4+wave*5
                cloth_pos[k+3]=wave*16
            end
        end
    """
    if compact:
        draw = ' assert(render.grid_xyz(obj,cloth_pos,nx,ny,-hh))'
    else:
        draw += ' assert(#verts==23814)'
    cmd = (facade() if gpu else '') + ' '.join(geometry.splitlines()) + ' ' + draw
    if gpu:
        cmd += ' assert(commits==1)'
    text = project(False).replace(f'frame=0,{COUNT-1}', f'frame=0,{MESH_FRAMES-1}')
    before, tail = text.split('スクリプト=', 1)
    return before + 'スクリプト=' + cmd + '\n' + tail.split('\n', 1)[1]


def verify_mesh(folder):
    check_profile(folder)
    samples = []
    with tempfile.TemporaryFile(dir=folder) as ref:
        hashes, host = capture(folder, mesh_project(False), MESH_FRAMES, 0, expected_scripts=0,
                               inspect_frame=lambda _, block: ref.write(block))
        if len(set(hashes)) != MESH_FRAMES:
            raise RuntimeError('XPBD reference mesh did not animate')
        ref.seek(0)

        def compare(i, block):
            a = np.frombuffer(ref.read(len(block)), 'u1')
            b = np.frombuffer(block, 'u1')
            delta = np.abs(np.subtract(a, b, dtype=np.int16)).reshape(-1, 3)
            samples.append(dict(frame=i, peak=int(delta.max()), changed=int(delta.any(axis=1).sum())))

        for compact in (False, True):
            samples.clear()
            ref.seek(0)
            _, gpu = capture(folder, mesh_project(True, compact), MESH_FRAMES, 0,
                             expected_scripts=MESH_FRAMES, inspect_frame=compare)
            print(json.dumps(dict(path='grid_xyz' if compact else 'mesh', vertices=23814,
                                  host=host, candidate=gpu, metrics=samples)), flush=True)
            if any(sample['peak'] > 1 for sample in samples):
                raise RuntimeError('XPBD mesh exceeded framebuffer edge tolerance')


def verify(folder, dense=False):
    check_profile(folder)
    count = 5 if dense else COUNT
    samples = []
    with tempfile.TemporaryFile(dir=folder) as ref:
        def compare(i, b):
            a = np.frombuffer(ref.read(len(b)), 'u1')
            d = np.abs(np.subtract(a, np.frombuffer(b, 'u1'), dtype=np.int16)).reshape(-1, 3)
            samples.append((int(d.max()), int(d.any(axis=1).sum()), float(d.mean())))

        base, host = capture(folder, project(False, dense=dense), count, 0, inspect_frame=lambda i, b: ref.write(b),
                             expected_scripts=0)
        if len(set(base)) != count:
            raise RuntimeError('Control animation did not advance')
        for sdk in (False, True):
            samples.clear()
            ref.seek(0)
            _, results = capture(folder, project(True, sdk, dense), count, 0, inspect_frame=compare,
                                 expected_scripts=count)
            spans = range(6) if dense else (0, 12, 24, 36, 48, 65, COUNT)
            metrics = {}
            for start, end in zip(spans, spans[1:]):
                section = samples[start:end]
                metrics[f'{start}-{end-1}'] = dict(peak=max(x[0] for x in section),
                                                    changed=sum(x[1] for x in section))
            print(json.dumps(dict(path='sdk' if sdk else 'gpu', metrics=metrics,
                                  host=host, candidate=results)), flush=True)
            if any(peak > 1 for peak, _, _ in samples):
                raise RuntimeError('Unexpected difference from original polygon output')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, required=True)
    cases = parser.add_mutually_exclusive_group()
    cases.add_argument('--mesh', action='store_true', help='Test 23,814 XPBD triangle vertices in one framebuffer draw')
    cases.add_argument('--dense', action='store_true', help='Test up to 4096 quads in one upload')
    args = parser.parse_args()
    if args.mesh:
        verify_mesh(args.profile.absolute())
    else:
        verify(args.profile.absolute(), args.dense)
