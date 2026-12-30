"""Check the two-object #289 trajectory hand-off in a real AviUtl2 script VM."""
import argparse
import csv
from pathlib import Path

import numpy as np

from layer_cases import example
from standard_output import capture, check_profile


PACK = Path(__file__).resolve().parents[2] / 'Script/[Aul2Box_Pack]'
# Exercise both ends, interpolation on either side of the array limit and
# non-integer indices. The emitter's Y coordinate changes each frame.
SAMPLES = [0, .5, 1, 24510.25, 65534.5, 65535, 65536, 65536.75, 73000, 76999.5, 77000]
COUNT = len(SAMPLES)


def lua(body):
    return ' '.join(line.partition('--')[0].strip() for line in body.splitlines())


def scripts(curved=False):
    producer = (PACK / '@Aul2Box_Spline.obj2').read_text('utf-8-sig').split('\n@Trackingライン\n', 1)[1]
    start = producer.index('local math_abs')
    end = producer.index('if guide_on and #raw_pts', start)
    produce = lua(producer[start:end])
    assert '_G._AUL2_BUS.trackline[slot] =' in produce and 'at = n_vis' in produce
    follow = (PACK / '@Aul2Box_Motion.anm2').read_text('utf-8-sig').split('-- Mode 1: Tetsu @Trackingライン上', 1)[1]
    begin = follow.index('local slot')
    stop = follow.index('    else\n        local span_k =', begin)
    consumed = follow[begin:stop].replace("local np = at", 'assert(bus.count==77001 and type(bus.at)=="function") local np = at')
    consume = lua(consumed) + ' end'
    assert 'local at =' in consume and 'sample_bus(pos_f)' in consume
    # Set the emitter's nominal duration locally. Only the 11 requested samples
    # are exported. Control points are in local coordinates of the two cards.
    a = ('local frame=obj.frame obj.alpha=0 '
         'local obj={totalframe=15400,framerate=30,frame=frame,scene_id=obj.scene_id,getinfo=obj.getinfo,originframe=obj.originframe} '
         'local tl_slot,tl_mode,tl_npts,tl_prog,tl_len,tl_draw=3,1,2,100,100,0 '
         'local tl_pts={-160,-40+frame,160,40+frame} local placement={precision=500} '
         'local motion_time=0 ' + produce)
    time = 'local t=({' + ','.join(map(str, SAMPLES)) + '})[obj.frame+1]/77000 '
    b = (time + 'local tla_slot,tla_pos,tla_rel,orient,ease_mode=3,100*t,1,true,0 '
         'local math_atan2,math_sqrt,ang_off,RAD2DEG=math.atan2,math.sqrt,0,180/math.pi '
         'local raw_type,math_floor,math_min=type,math.floor,math.min '
         'local function safe_num(v,lo,hi,d) return v or d end local safe_int=safe_num ' + consume)
    control = time + 'obj.ox=-160+320*t obj.oy=-40+80*t+obj.frame obj.rz=math.atan2(80,320)*(180/math.pi)'
    if curved:
        # The reference reads the original live closure inside the same
        # control. The second run must cross two isolated control scopes.
        a = a.replace('=3,1,2,100,100,0', '=3,2,4,100,100,0').replace(
            'local tl_pts={-160,-40+frame,160,40+frame}',
            'local tl_3d,tl_wob,tl_grav=1,6,-16 '
            'local tl_pts={-160,-40+frame,0,-60,107,7,120,-114,-12,160,45+frame,0}')
        control = 'do local global=nil ' + a + ' end obj.alpha=1 do local global=nil ' + b + ' end'
    return a, b, control


def fixture(active, curved=False):
    a, b, control = scripts(curved)
    head, card = example('Builtin-Group').split('[1]\n')[0].split('[0]\n')
    card = card.replace('0,179', f'0,{COUNT-1}').replace('サイズ=196', 'サイズ=24')
    card = card.replace('X=-70.00', 'X=0.00').replace('Z軸回転=12.00', 'Z軸回転=0.00')
    for i, code in enumerate((a, b) if active else ('obj.alpha=0', control)):
        block = card.replace('layer=1', f'layer={i}').replace('[0.', f'[{i}.')
        script = f'[{i}.1]\neffect.name=スクリプト制御\nスクリプト={code}\n[{i}.2]'
        head += f'[{i}]\n' + block.replace(f'[{i}.1]', script)
    return head


def verify(profile, output, curved=False):
    check_profile(profile)
    refs, rows = [], []

    def reference(i, block):
        bgr = np.frombuffer(block, 'u1').reshape(360, 640, 3)[::-1]
        y, x = np.nonzero(bgr.max(axis=2) > 100)
        t = SAMPLES[i]/77000
        if not x.size or (not curved and (abs(x.mean()+.5-(160+320*t)) > 1 or
                                         abs(y.mean()+.5-(140+80*t+i)) > 1)):
            raise ValueError(f'Invalid reference position at {i} count={x.size} x={x.mean()} y={y.mean()}')
        refs.append(bgr.copy())

    def compare(i, block):
        bgr = np.frombuffer(block, 'u1').reshape(360, 640, 3)[::-1]
        error = np.abs(refs[i].astype('i2') - bgr)
        rows.append((i, SAMPLES[i], int(error.any(axis=-1).sum()), int(error.max())))

    _, control = capture(profile, fixture(False, curved), COUNT, 0, inspect_frame=reference)
    _, active = capture(profile, fixture(True, curved), COUNT, 0, inspect_frame=compare)
    print("video_us", control["video_us"], active["video_us"])
    if len({hash(frame.tobytes()) for frame in refs}) < 6:
        raise ValueError("The control did not follow the path")
    with output.open('x', encoding='utf8', newline='') as f:
        writer = csv.writer(f, lineterminator='\n')
        writer.writerow(('frame', 'segment', 'changed_pixels', 'peak_bgr'))
        writer.writerows(rows)
    if len(rows) != COUNT or any(row[-1] for row in rows):
        raise ValueError(f'Unexpected trajectory result: {rows}')
    print(f'{COUNT} full frames identical to the reference path')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--curve', action='store_true', help='Compare against a same-object 3D curve with wind and gravity.')
    args = parser.parse_args()
    verify(args.profile, args.output, args.curve)
