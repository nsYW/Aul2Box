"""Run the transition kernels through the installed GfxCore in a static two-layer project."""
import argparse
from pathlib import Path

import numpy as np

from script_cases import project
from standard_output import capture, check_profile


def verify(folder):
    check_profile(folder)
    base, frames = project('flat', False)
    # A Script Control object has no scene-change slider. Feed the two actual
    # image resources and known positions to the shader dispatcher directly.
    # Use the module directly so no host pixelshader fallback can mask a failure.
    body = """
    local g=obj.module('GfxCore_GPU')
    local i=obj.frame
    local name,p
    if i<5 then
        name='scn_luma_dissolve@網点ディザ切@Aul2Box_Transition'
        p={-4096+3072*i,4096,3,0,0,0,0,0}
    else
        name='scn_classic_slide'
        local v=(i-5)%2
        local n=i<7 and 1 or 256
        p={v==0 and obj.w or obj.h,v,i<7 and 0 or 8,n,0,0,0,0}
        for k=0,n do p[9+k]=.25+.5*k/n end
        while #p%4~=0 do p[#p+1]=0 end
    end
    local t=g.prepare_shader(name,'object',{'object','framebuffer'},p,2,0,0,0)
    obj.effect('GfxCore::Dispatch','token',t,'token_str',string.format('%.0f',t))
    assert(g.dispatch_status(t)==1)
    """
    prefix, card = base.split('[1]\n')
    assert frames == 9 and card.count('スクリプト=obj.ox=obj.ox') == 1
    scene = prefix+'[1]\n'+card.replace('スクリプト=obj.ox=obj.ox', 'スクリプト='+' '.join(body.split()))
    reference, _ = capture(folder, base, frames, 0, expected_scripts=0)
    if len(set(reference)) != 1:
        raise RuntimeError('Moving reference image')
    samples = []

    def inspect(i, data):
        # Orange comes from the top circle only. It must disappear as the
        # luma threshold rises, then return during the two half-scene slides.
        pixels = np.frombuffer(data, 'u1').reshape(-1, 3)
        samples.append(int(pixels[:, 2].astype('i4').sum()))

    result, stats = capture(folder, scene, frames, 0, expected_scripts=0, inspect_frame=inspect)
    print('GfxCore transition shaders', stats, 'red channel sums', samples, flush=True)
    if result[0] != reference[0] or not all(a > b for a, b in zip(samples[:4], samples[1:5])):
        raise RuntimeError('Luma key endpoints or intermediate frames failed')
    if len(set(result[5:])) != 4 or min(samples[5:]) <= samples[4]:
        raise RuntimeError('Slide axes, blur or extended knot table failed')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path)
    verify(parser.parse_args().profile)
