"""Compare moving card edges and near-depth camera crossings with AviUtl2."""
import argparse
import hashlib
import json
import re
import tempfile
from pathlib import Path

import numpy as np

from layer_cases import example, native_control
from script_cases import project
from standard_output import capture, check_profile


def crossing(fov, distance):
    # Ten evenly spaced samples, avoiding the exact tie at zero. At a
    # true tie the renderer deliberately retains the host's layer order.
    raw = example('Camera-Pair').replace('0,179', '0,9')
    square, tail = raw.split('[1]\n')
    circle, camera = tail.split('[2]\n')
    square = square.replace('X=-70.00', 'X=0').replace('Y軸回転=34.00', 'Y軸回転=0')
    circle = (circle.replace('X=64.00', 'X=0').replace('Y軸回転=-32.00', 'Y軸回転=0')
              .replace('\nZ=0.00\n', '\nZ=-0.45,0.45,直線移動,0\n'))
    camera = (camera.replace('X=-450.00,450.00,直線移動,0', 'X=0').replace('Y=-120.00', 'Y=0')
              .replace('Z=-1024.00', f'Z=-{distance}').replace('視野角=45.00', f'視野角={fov}'))
    return square + '[1]\n' + circle + '[2]\n' + camera, 10


def third_card(pair, frames, x, z, order='234'):
    raw = pair.replace('対象レイヤー数=2', '対象レイヤー数=3')
    raw += (f'[3]\nlayer=4\nframe=0,{frames-1}\n[3.0]\neffect.name=図形\n図形の種類=四角形\n'
            f'サイズ=62\nライン幅=4000\n色=00ff00\n[3.1]\neffect.name=標準描画\n'
            f'X={x}\nY=0\nZ={z}\nグループ制御=1\n透明度=40\n合成モード=通常\n')
    return re.sub(r'(?m)^layer=([234])$', lambda m: 'layer=' + order[int(m[1]) - 2], raw)


def depth_probe(folder, opaque=False):
    # Probe three translucent layers in a single export. Record the center
    # pixel before and behind the crossing and within its transition band.
    pair, count = crossing(45, 1024)
    if not opaque:
        pair = pair.replace('透明度=0.00', '透明度=30.00')
    probes = [(z, order) for z in (-120, 120, 0.02) for order in ('234', '342')]
    output = pair.split('[0]\n')[0]
    frames = count * len(probes)
    for i, (z, order) in enumerate(probes):
        raw = '[0]\n' + third_card(pair, count, 0, z, order).split('[0]\n')[1]
        raw = raw.replace(f'frame=0,{count-1}', f'frame={i*count},{(i+1)*count-1}')
        output += re.sub(r'(?m)^\[([0123])([.\]])', lambda m: f'[{4*i+int(m[1])}{m[2]}', raw)
    for backend, text, draws in [('host', native_control(output, frames, True), 0),
                                 ('mesh', output, frames * 3)]:
        rgb = []
        offset = (180 * 640 + 320) * 3
        capture(folder, text, frames, draws, expected_scripts=0,
                inspect_frame=lambda i, b: rgb.append(tuple(b[offset:offset+3][::-1])))
        for i, (z, order) in enumerate(probes):
            print(json.dumps(dict(backend=backend, z=z, order=order,
                                  rgb=rgb[i*count:(i+1)*count])), flush=True)


def compare(folder, name, candidate, frames, *, script=False, layers=2, center=None):
    check_profile(folder)
    reference = native_control(candidate, frames, True)
    if script:
        reference, _ = project('camera', False)
    metrics = []
    red = []
    with tempfile.TemporaryFile(dir=folder) as baseline:
        def inspect(index, raw):
            host = np.frombuffer(baseline.read(len(raw)), 'u1').reshape(360, 640, 3)
            actual = np.frombuffer(raw, 'u1').reshape(host.shape)
            delta = np.abs(np.subtract(host, actual, dtype=np.int16)).max(axis=2)
            metrics.append((int(delta.max()), int(np.count_nonzero(delta))))
            red.append(int(host[180, 320, 2]))
            if center is not None:
                center.append(hashlib.sha256(actual[:, 240:400].tobytes()).digest())

        hashes, _ = capture(folder, reference, frames, 0, expected_scripts=0,
                            inspect_frame=lambda i, b: baseline.write(b))
        baseline.seek(0)
        direct, counters = capture(folder, candidate, frames, 0 if script else layers * frames,
                                   expected_scripts=layers * frames if script else 0, inspect_frame=inspect)
    peak, changed = zip(*metrics)
    print(json.dumps(dict(case=name, peak=max(peak), changed=sum(changed), **counters)), flush=True)
    if name.startswith('cross-'):
        if len(set(red)) < 4 or red != sorted(red, reverse=True):
            raise RuntimeError(f'Host control did not cross in depth: {red}')
    elif name == 'translucent-pair':
        if len(set(red)) != 2 or red != sorted(red, reverse=True):
            raise RuntimeError(f'Two translucent cards should switch in strict depth order: {red}')
    elif len(set(hashes)) != frames:
        raise RuntimeError('Camera did not move on each frame')
    if max(peak) > 3:
        raise RuntimeError(f'{name} maximum error at frame {peak.index(max(peak))}')
    return direct


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path)
    parser.add_argument('--probe', action='store_true', help='report translucent three-card depth samples')
    parser.add_argument('--probe-opaque', action='store_true', help='include one opaque depth writer')
    parser.add_argument('--full', action='store_true', help='also check all 180 camera positions for edge loss')
    args = parser.parse_args()
    folder = args.profile.absolute()
    if args.probe or args.probe_opaque:
        depth_probe(folder, args.probe_opaque)
        raise SystemExit
    if args.full:
        compare(folder, 'orbit-full', example('Camera-Pair'), 180)
    script, frames = project('camera', True)
    direct = compare(folder, 'orbit-script', script, frames, script=True)
    pair = example('Camera-Pair').replace('0,179', f'0,{frames-1}')
    center = []
    auto = compare(folder, 'orbit-group', pair, frames, center=center)
    if auto != direct:
        raise RuntimeError('Script and shared group differ on identical camera motion')
    # A disjoint earlier draw must not change any sample of the crossing.
    isolated = []
    extra = compare(folder, 'orbit-isolated', third_card(pair, frames, 360, 0, '342'),
                    frames, layers=3, center=isolated)
    if center != isolated or any(a == b for a, b in zip(auto, extra)):
        raise RuntimeError('An unrelated card is invisible or interferes with the crossing')
    for lens, distance in ((45, 1024), (60, 1024), (45, 512)):
        compare(folder, f'cross-{lens}-{distance}', *crossing(lens, distance))
    pair, frames = crossing(45, 1024)
    compare(folder, 'translucent-pair', pair.replace('透明度=0.00', '透明度=30.00'), frames)
    compare(folder, 'cross-three', third_card(pair, frames, 0, .02), frames, layers=3)
    compare(folder, 'cross-opaque', pair.replace('透明度=15.00', '透明度=0.00'), frames)
