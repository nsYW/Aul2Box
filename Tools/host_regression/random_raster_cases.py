"""Validate the random raster marker and compare the native integral to Script2."""
import argparse
import math
import json
from pathlib import Path
import tempfile

import numpy as np

from layer_cases import example
from effect_cases import bridge
from standard_output import capture


# Amplitude, wavelength, cycles/s, vertical, random amplitude.
CASES = [(100, 80, 0, 0, 0), (100, 80, 1, 0, 0),
         (100, 80, 0, 0, 1), (100, 80, 0, 0, 1),
         (100, 80, 0, 1, 1), (100, 80, 1, 0, 1),
         (100, 80, 1, 0, 1), (100, 40, 0, 0, 1),
         (50, 80, 0, 0, 1), (100, 400, 0, 0, 1),
         (100, 5, 0, 0, 1), (100, 8, 0, 0, 1),
         (100, 4, 0, 0, 1), (100, 1, 0, 0, 1)]


def project(cmd, frames):
    base = example('Builtin-Group').split('[1]\n')[0].replace('0,179', f'0,{frames-1}')
    base = base.replace('layer=1', 'layer=0').replace('X=-70.00', 'X=0.00').replace('Z軸回転=12.00', 'Z軸回転=0.00')
    return base.replace('[0.1]', '[0.1]\neffect.name=スクリプト制御\nスクリプト=' +
                        ' '.join(cmd.splitlines()) + '\n[0.2]')


def fixture(cases, thickness=32):
    args = ','.join('{' + ','.join(map(str, c)) + '}' for c in cases)
    cmd = ('local args={' + args + '} local q=args[obj.frame+1] local a,h,c,v,r=q[1],q[2],q[3],q[4],q[5] '
           f'obj.clearbuffer("object",v==1 and 256 or {thickness},v==1 and {thickness} or 256,0xffffff) '
           'obj.effect("ラスター","横幅",a,"高さ",h,"周期",c,"縦ラスター",v,"ランダム振幅",r)')
    return project(cmd, len(cases))


def limits(bgr, vertical, thickness):
    image = np.frombuffer(bgr, 'u1').reshape(360, 640, 3)[::-1, :, 2]
    if vertical:
        image = image.T
    cy, cx = np.array(image.shape) // 2
    mask = image[cy - 128:cy + 128] > 0
    if not mask.any(axis=1).all():
        raise RuntimeError("Missing calibration scanline")
    lo = mask[:, ::-1].argmax(axis=1) - cx + thickness // 2
    hi = cx - thickness // 2 - mask.argmax(axis=1)
    if np.any(hi < lo):
        raise RuntimeError("Rectangle width changed unexpectedly")
    return np.array([lo, hi])


def regular(case, frame):
    amplitude, wavelength, cycle, _, _ = case
    rows = np.arange(-128, 128)[None, :] + np.array([[-1], [1]])
    raw = np.rint(np.sin((rows / wavelength + frame * cycle / 30) * (2 * np.pi)) * amplitude)
    return np.sort(raw + (raw < 0), axis=0)


def measure(folder, cases=CASES, thickness=32):
    result = []
    capture(folder, fixture(cases, thickness), len(cases), 0,
            inspect_frame=lambda i, b: result.append(limits(b, cases[i][3], thickness)), expected_scripts=0)
    for i, case in enumerate(cases):
        if not case[4] and np.max(np.abs(regular(case, i) - result[i])) > 1:
            raise RuntimeError(f"Non-random calibration failed at frame {i}")
    return np.array(result)


def compare(folder, cases, width=3840, height=2160):
    # Charge the same parser and fixture costs on both exports. Distinct edges,
    # transparent gaps and partly opaque overlaps expose incorrect averaging.
    expected = [int(width * height >= 3840 * 2160 and (height if vertical else width) >= 3840 and
                    amplitude >= 768 and amplitude * abs(math.sin(math.tau / math.floor(wave + .5))) >= 760)
                for amplitude, wave, _, vertical in cases]
    params = ','.join('{' + ','.join(map(str, (*c, want))) + '}' for c, want in zip(cases, expected))
    setup = (bridge() + ' local args={' + params + '} local q=args[obj.frame+1] '
             f'local w,h={width},{height} ' + """
             obj.setoption('drawtarget','tempbuffer',w,h)
             obj.clearbuffer('object',math.floor(w*.84),math.floor(h*.72),0xff70be)
             obj.draw(0,0,0,1,.75)
             obj.clearbuffer('object',math.floor(w*.21),h,0x00b6f7)
             obj.draw(0,0,0,1,.55,0,0,27)
             obj.draw(-w*.38,-h*.3,0,.8,1)
             obj.draw(w*.42,h*.31,0,.65,1)
             obj.copybuffer('object','tempbuffer')
             obj.setoption('drawtarget','framebuffer')
             """)

    def make(native):
        invoke = "render.effect(obj," if native else "obj.effect("
        cmd = (setup + invoke + "'ラスター','横幅',q[1],'高さ',q[2],'周期',q[3],'縦ラスター',q[4],'ランダム振幅',1) ")
        # Both sides pay for the exact same presentation. A missing native
        # receipt, or a submission below the threshold, fails the frame count.
        target = 'q[5]' if native else '0'
        cmd += (f"if commits=={target} then obj.effect('GfxCore::Dispatch','token_str',"
                "'present@'..string.format('%.0f',obj.effect_id)) end")
        return project(cmd, len(cases))

    stats = []
    with tempfile.TemporaryFile(dir=folder) as reference:
        def inspect(i, data):
            host = np.frombuffer(reference.read(len(data)), 'u1')
            diff = np.abs(np.subtract(host, np.frombuffer(data, 'u1'), dtype=np.int16)).reshape(-1, 3)
            stats.append((int(diff.max()), int((diff > 1).any(axis=1).sum()), int(diff.sum())))

        _, original = capture(folder, make(False), len(cases), 0,
                              inspect_frame=lambda i, b: reference.write(b), expected_scripts=len(cases))
        reference.seek(0)
        _, native = capture(folder, make(True), len(cases), 0, inspect_frame=inspect,
                            expected_scripts=len(cases))
    print(json.dumps(dict(size=[width, height], native_frames=sum(expected), original=original, native=native,
                          peak=max(s[0] for s in stats), equal=stats.count((0, 0, 0)),
                          errors={i: v for i, v in enumerate(stats) if v[0] > 1})), flush=True)
    if any(s[0] > 1 for s in stats):
        raise RuntimeError('Random raster exceeded one BGR code value')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, required=True)
    parser.add_argument('--benchmark', action='store_true')
    args = parser.parse_args()
    folder = args.profile.absolute()
    if not np.array_equal(measure(folder, thickness=2), measure(folder, thickness=64)):
        raise RuntimeError("The marker and source have different scanline limits")
    cases = [(a, h, c, v) for v in (0, 1) for a, h, c in
             ((512, 4, 1), (767.9, 2, 1), (768, 4, 1.37), (800, 2, 1), (873.2, 4.1, 1.25), (1000, 400, 0))]
    compare(folder, cases)
    compare(folder, cases, 3839, 2160)
    compare(folder, cases, 3841, 2161)
    compare(folder, cases, 2160, 3840)
    if args.benchmark:
        for a, h in ((768, 4), (1000, 4), (768, 80)):
            compare(folder, [(a, h, 1.37, 0)] * 48)
