"""Compare Type3 light streaks and Type4 fallback against AviUtl2 at the dispatch limits."""
import argparse
import json
from pathlib import Path
from io import BytesIO

import numpy as np

from effect_cases import bridge
from random_raster_cases import project
from standard_output import capture


def compare(folder, width, height, cases):
    # A matching native receipt is mandatory only for the accelerated frames.
    route = [int(c[0] == 2 and height >= 1024 and width * height >= 4_000_000) for c in cases]
    args = ','.join('{' + ','.join(map(str, c)) + '}' for c in cases)
    setup = (bridge() + ' local args={' + args + '} local q=args[obj.frame+1] '
             f'local w,h={width},{height} ' + """
             obj.setoption("drawtarget","tempbuffer",w,h)
             obj.clearbuffer("object",w,h,0xc054ef)
             obj.draw(0,0,0,1,0.63)
             obj.clearbuffer("object",math.floor(w*.20),h,0x00f3ba)
             obj.draw(23,0,0,1,.55,0,0,35)
             obj.copybuffer("object","tempbuffer")
             obj.setoption("drawtarget","framebuffer")
             """)

    def make(native):
        call = 'render.effect(obj,' if native else 'obj.effect('
        commits = '1' if native and any(route) else '0'
        code = (setup + 'if q[1]==2 then ' + call +
                '"ノイズ","type",2,"周期X",50,"周期Y",0,"しきい値",q[2],"速度Y",q[3]) else ' +
                call + '"ノイズ","type",3,"周期X",14.48,"周期Y",0,"強さ",q[2]) end '
                'obj.setoption("drawtarget","tempbuffer",w,h) '
                'obj.clearbuffer("tempbuffer",0x102438) obj.draw() '
                'obj.copybuffer("object","tempbuffer") obj.setoption("drawtarget","framebuffer") '
                f"if commits==(q[1]==2 and {commits} or 0) then obj.effect('GfxCore::Dispatch','token_str',"
                "'present@'..string.format('%.0f',obj.effect_id)) end")
        return project(code, len(cases))

    errors = []
    with BytesIO() as reference:
        def inspect(i, data):
            host = np.frombuffer(reference.read(len(data)), 'u1')
            diff = np.abs(np.subtract(host, np.frombuffer(data, 'u1'), dtype=np.int16)).reshape(-1, 3)
            errors.append((int(diff.max()), int((diff > 1).any(axis=1).sum()), int(diff.sum())))

        _, host = capture(folder, make(False), len(cases), 0, inspect_frame=lambda i, b: reference.write(b),
                          expected_scripts=len(cases))
        reference.seek(0)
        _, native = capture(folder, make(True), len(cases), 0, inspect_frame=inspect, expected_scripts=len(cases))
    print(json.dumps(dict(size=[width, height], original=host, native=native, accelerated=sum(route),
                          peak=max(s[0] for s in errors), equal=errors.count((0, 0, 0)),
                          errors={i: v for i, v in enumerate(errors) if v[0] > route[i]})), flush=True)
    if any(s[0] > route[i] for i, s in enumerate(errors)):
        raise RuntimeError('Column noise exceeded one BGR code or fallback differed from the host')


CASES = [(2, 0, 0), (2, 10, -25.38), (2, 17.6, 1.23), (2, 25, 1000), (2, 70, -1000),
         (2, 95, 0), (2, 100, 0), (3, 0), (3, 25), (3, 80), (3, 98.3), (3, 100)]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, required=True)
    parser.add_argument('--benchmark', action='store_true')
    args = parser.parse_args()
    folder = args.profile.absolute()
    compare(folder, 1999, 2000, CASES)
    compare(folder, 4000, 1023, CASES)
    compare(folder, 2000, 2000, CASES)
    compare(folder, 2001, 2001, CASES)
    if args.benchmark:
        for size in (1080, 2000, 4000):
            compare(folder, size, size, [(2, 20, -25.38)] * 48)
