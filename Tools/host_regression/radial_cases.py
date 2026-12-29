"""Compare off-axis radial blur on rotated stripes with AviUtl2 in the isolated profile.

The input object may exceed the 640x360 output viewport. Compare every exported
BGR pixel, with identical presentation calls on the control and candidate.
"""
import argparse
from io import BytesIO
import json
from pathlib import Path

import numpy as np

from effect_cases import bridge
from random_raster_cases import project
from standard_output import capture


def compare(folder, cases):
    # w, h, strength, focus X/Y, required number of native filter receipts
    args = ','.join('{' + ','.join(map(str, row)) + '}' for row in cases)
    setup = bridge() + ' local args={' + args + '} local q=args[obj.frame+1] ' + """
        local w,h=q[1],q[2]
        obj.setoption('drawtarget','tempbuffer',w,h)
        obj.clearbuffer('tempbuffer',0xb02361)
        obj.clearbuffer('object',math.floor(w*.24),math.floor(h*.90),0x12abfb)
        obj.draw(7,4,0,1,.69,0,0,27)
        obj.clearbuffer('object',w,2,0x01ff80)
        for y=-math.floor(h/2),math.floor(h/2),29 do obj.draw(0,y) end
        obj.copybuffer('object','tempbuffer')
        obj.setoption('drawtarget','framebuffer')
        obj.cx,obj.cy=3,-2
        """

    def fixture(native):
        call = 'render.effect(obj,' if native else 'obj.effect('
        receipt = 'q[6]' if native else '0'
        code = (setup + call + "'放射ブラー','範囲',q[3],'X',q[4],'Y',q[5]) "
                f"if commits=={receipt} then obj.effect('GfxCore::Dispatch','token_str',"
                "'present@'..string.format('%.0f',obj.effect_id)) end")
        return project(code, len(cases))

    errors = {}
    peaks = []
    with BytesIO() as reference:
        def inspect(index, data):
            host = np.frombuffer(reference.read(len(data)), 'u1')
            diff = np.abs(np.subtract(host, np.frombuffer(data, 'u1'), dtype=np.int16))
            peaks.append(int(diff.max()))
            if peaks[-1] > cases[index][-1]:
                errors[index] = dict(params=cases[index], peak=peaks[-1])

        _, host = capture(folder, fixture(False), len(cases), 0, expected_scripts=len(cases),
                          inspect_frame=lambda _, data: reference.write(data))
        reference.seek(0)
        _, native = capture(folder, fixture(True), len(cases), 0, expected_scripts=len(cases),
                            inspect_frame=inspect)
    print(json.dumps(dict(original=host, native=native, accelerated=sum(row[-1] for row in cases),
                          exact=peaks.count(0), peak=max(peaks), errors=errors)), flush=True)
    if errors:
        raise RuntimeError('Native result exceeded one BGR code or host fallback differed')


def sweep(width, height, strengths, repeats):
    return [(width, height, r, x, y, 1) for r in strengths
            for x, y in [(43, -21), (87, -36), (-117, 91)] * repeats]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, required=True)
    parser.add_argument('--benchmark', action='store_true')
    options = parser.parse_args()
    profile = options.profile.absolute()
    compare(profile, [(959, 540, 40, 43, -21, 0), (960, 540, 39.99, 43, -21, 0),
                      (960, 540, 40, .1, -21, 0), (960, 540, 40, 43, -21, 1),
                      *sweep(1280, 720, (40, 50), 1), *sweep(960, 540, (58, 66, 70), 1)])
    if options.benchmark:
        compare(profile, sweep(1280, 720, (40, 50), 3))
        compare(profile, sweep(960, 540, (58, 66, 70), 4))
