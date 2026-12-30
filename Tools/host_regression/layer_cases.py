"""Additional native-host coverage for group output. Run with an isolated QA profile."""
import argparse
import json
import re
import shutil
import tempfile
from pathlib import Path

import numpy as np

from standard_output import DOCS, capture, check_profile

MODES = '通常 加算 減算 乗算 スクリーン オーバーレイ 比較(明) 比較(暗) 輝度 色差 陰影 明暗 差分'.split()


def example(name):
    return (DOCS / f'GfxCore-{name}.aup2').read_text(encoding='utf-8-sig')


def native_control(project, frames, camera):
    if camera:
        return re.sub(r'(?m)^layer=(\d+)$', lambda m: f'layer={int(m[1])-1}', project)
    head, body = project.split('[0]\n', 1)
    body = re.sub(r'(?m)^\[(\d+)([.\]])', lambda m: f'[{int(m[1])+1}{m[2]}', '[0]\n' + body)
    return (head + f'[0]\nlayer=0\nframe=0,{frames-1}\n[0.0]\neffect.name=グループ制御\n'
            '対象レイヤー数=0\n' + body)


def parts(camera=False, spacing=1):
    head, body = example('Builtin-Group').split('[0]\n', 1)
    square, circle = body.split('[1]\n', 1)
    cases = []
    for name, cfg in [('オブジェクト分割', '横分割数=3\n縦分割数=2'),
                      ('画像ループ', '横回数=2\n縦回数=1\n個別オブジェクト=1'),
                      ('ドロップシャドウ', '影を別オブジェクトで描画=1\nX=21')]:
        split = circle.replace('[1.1]', f'[1.1]\neffect.name={name}\n{cfg}\n[1.2]')
        cases.append((name, square, split, None))
    text = (circle.split('effect.name=図形')[0] + 'effect.name=テキスト\nサイズ=48.00\n'
            'テキスト=ABCD\n文字毎に個別オブジェクト=1\nオブジェクトの長さを自動調節=0\n'
            '[1.1]' + circle.split('[1.1]')[1])
    cases.append(('letters', square, text, None))
    if not camera:
        source = square.replace('[0.1]', '[0.1]\neffect.name=ぼかし\n範囲=12\n[0.2]')
        child = circle.replace('X=64.00', 'X=14.00')
        clipped = child.replace('layer=2', 'layer=2\nclipping.upper=1\ncamera=0')
        for mode in ['通常', '加算', '乗算', 'オーバーレイ', '差分']:
            cases.append(('clip-' + mode, source, clipped.replace('通常', mode), None))
            if mode != '通常':
                cases.append(('source-' + mode, source.replace('通常', mode), clipped, None))
        cases.append(('explicit', source.replace('layer=1', 'layer=1\nclipping=1'), child, None))
    group = (f'layer=1\nframe=0,179\n[2.0]\neffect.name=グループ制御\n対象レイヤー数={1+spacing}\n'
             'X=11\nY=5\nZ軸回転=13\n拡大率=95\n')
    for mode in ['通常', '加算', 'オーバーレイ']:
        cases.append(('nested-' + mode, square, circle.replace('通常', mode), group))
    blocks = []
    count = len(cases) * 3
    for i, (_, left, right, control) in enumerate(cases):
        for layer, item in [(2, left), (2+spacing, right), (1, control)]:
            if item is None:
                continue
            row = re.sub(r'(?m)^layer=\d+$', f'layer={layer + int(camera)}', item)
            row = row.replace('0,179', f'{3*i},{3*i+2}')
            number = len(blocks)
            blocks.append(f'[{number}]\n' + re.sub(r'(?m)^\[\d+\.', f'[{number}.', row))
    if camera:
        lens = example('Camera-Pair').split('[2]\n')[1].replace('対象レイヤー数=2', f'対象レイヤー数={2+spacing}')
        lens = lens.replace('0,179', f'0,{count-1}').replace('[2.', f'[{len(blocks)}.')
        blocks.append(f'[{len(blocks)}]\n' + lens)
    return head + ''.join(blocks), [c[0] for c in cases]


def camera_clips(axial=False, *, nested_z=None):
    """Each link spans three frames. Camera selects upper/lower participation."""
    head, body = example('Builtin-Group').split('[0]\n', 1)
    square, circle = body.split('[1]\n', 1)
    lens = example('Camera-Pair').split('[2]\n')[1].replace('対象レイヤー数=2', '対象レイヤー数=3')
    if axial:
        lens = lens.replace('X=-450.00,450.00,直線移動,0', 'X=0.00').replace('Y=-120.00', 'Y=0.00')
    group = ('layer=2\nframe=0,179\n[2.0]\neffect.name=グループ制御\n対象レイヤー数=2\n'
             'X=11\nY=5\nZ軸回転=13\n拡大率=95\n')
    blocks, labels = [], []
    for nested in (False, True):
        for kind in ('upper', 'dedicated'):
            for cam in ('11', '10', '01', '00'):
                first = len(labels) * 3
                labels.append(f'{kind}-{cam}' + ('-nested' if nested else ''))
                a, b = f'layer=3\ncamera={cam[0]}', f'layer=4\ncamera={cam[1]}'
                if kind == 'upper':
                    b += '\nclipping.upper=1'
                else:
                    a += '\nclipping=1'
                left = square.replace('layer=1', a)
                right = circle.replace('layer=2', b).replace('X=64.00', 'X=14.00')
                if nested_z is not None and nested and kind == 'upper' and cam == '11':
                    # Vary only the second card of the index-24 camera pair.
                    if right.count('\nZ=0.00\n') != 1:
                        raise ValueError('Camera fixture has no unique Z track')
                    right = right.replace('\nZ=0.00\n', f'\nZ={nested_z:.2f}\n')
                for row in ([left, right, group] if nested else [left, right]):
                    idx = len(blocks)
                    item = row.replace('0,179', f'{first},{first+2}')
                    blocks.append(f'[{idx}]\n' + re.sub(r'(?m)^\[\d+\.', f'[{idx}.', item))
    idx = len(blocks)
    blocks.append(f'[{idx}]\n' + lens.replace('[2.', f'[{idx}.').replace('0,179', f'0,{len(labels)*3-1}'))
    return head + ''.join(blocks), labels


def blends():
    header, body = example('Camera-Pair').split('[1]\n')
    circle, camera = body.split('[2]\n')
    stop = len(MODES) * 3 - 1
    output = header.replace('0,179', f'0,{stop}')
    for i, mode in enumerate(MODES):
        row = circle.replace('0,179', f'{3*i},{3*i+2}').replace('[1.', f'[{i+1}.')
        output += f'[{i+1}]\n' + row.replace('通常', mode)
    index = len(MODES) + 1
    camera = camera.replace('0,179', f'0,{stop}').replace('[2.', f'[{index}.')
    return output + f'[{index}]\n' + camera, MODES


def stack(total, step, spacing=1):
    header, body = example('Depth60').split('[0]\n')
    camera = body.split('[60]\n')[1].replace('対象レイヤー数=60', f'対象レイヤー数={1 + (total-1)*spacing}')
    plane = body.split('[1]\n')[0]
    output = header.replace('60 Transparent', f'{total} Transparent')
    for i in range(total):
        depth = (i - (total - 1) * .5) * (240 / total)
        slot = total - 1 - i if step == -1 else i * step % total
        color = ('ff0000', '00ff00', '0000ff')[3*i // total]
        row = plane.replace('[0.', f'[{i}.').replace('Z=-118.00', f'Z={depth:.3f}')
        row = row.replace('layer=2', f'layer={2+spacing*slot}').replace('色=ff0000', '色=' + color)
        output += f'[{i}]\n' + row
    output += f'[{total}]\n' + camera.replace('[60.', f'[{total}.')
    return output.replace('frame=0,11', 'frame=0,2')


def clip_ties(folder, host, frames, samples):
    """Confirm ambiguous edge samples against BOTH depth orders in the native host."""
    pose = 'X=14.00\nY=0.00\nZ=0.00'
    if pose not in host:
        raise RuntimeError('Missing depth reference object')
    controls = []
    for z in ('-0.01', '0.01'):
        ref = {}
        def inspect(i, frame):
            if i in samples:
                xy, _, _ = samples[i]
                ref[i] = np.frombuffer(frame, 'u1').reshape(-1, 3)[xy].astype(np.int16)
        capture(folder, host.replace(pose, pose[:-4]+z), frames, 0, inspect_frame=inspect)
        controls.append(ref)
    for i, (_, first, second) in samples.items():
        a, b = (c[i] for c in controls)
        def same(x, y):
            return np.max(np.abs(x-y), axis=1) <= 1
        opposite = (same(a, first) & same(b, second)) | (same(b, first) & same(a, second))
        if not opposite.all() or np.any(np.abs(a-b).max(axis=1) <= 30):
            raise RuntimeError(f'Frame {i} has a difference outside the two native depth orders')


def paired(folder, name, project, labels, camera, draws, fallbacks=0, *, check_ties=False):
    frames = len(labels) * 3
    host = native_control(project, frames, camera)
    check_profile(folder)
    if shutil.disk_usage(folder).free < 6 * 640 * 360 * frames + 96 * 1024**2:
        raise OSError("Insufficient space for paired comparison")
    metrics = []
    above_one = []
    samples = {}
    blends_used = MODES if labels == MODES else []
    expected = ([] if blends_used or name in ('camera-clips', 'camera-clips-axial') else [
        ('オブジェクト分割', '横分割数=3\n縦分割数=2'), ('画像ループ', '個別オブジェクト=1'),
        ('ドロップシャドウ', '影を別オブジェクトで描画=1'), ('テキスト', '文字毎に個別オブジェクト=1')])
    with tempfile.TemporaryFile(dir=folder) as reference:
        def inspect(index, frame):
            a = np.frombuffer(reference.read(len(frame)), dtype=np.uint8)
            b = np.frombuffer(frame, dtype=np.uint8)
            error = np.abs(np.subtract(a, b, dtype=np.int16)).reshape(-1, 3)
            peak = int(error.max())
            above_one.append(int(np.count_nonzero(error.max(axis=1) > 1)))
            if camera and labels[index//3] == 'ドロップシャドウ' and peak:
                raise RuntimeError(f'{name} separate camera shadow frame {index} peak error {peak}')
            if (check_ties and name == 'camera-clips' and peak > 1
                    and labels[index//3] in ('upper-11', 'upper-11-nested')):
                # Only the newly submitted coplanar pair is eligible. An
                # interior region with reversed order is never acceptable.
                bad = (error.max(axis=1)>1).reshape(360, 640)
                if (bad[1:] & bad[:-1]).any() or (bad[:,1:] & bad[:,:-1]).any():
                    raise RuntimeError(f'Contiguous depth error on frame {index}')
                xy = np.flatnonzero(bad)
                samples[index] = xy, a.reshape(-1, 3)[xy], b.reshape(-1, 3)[xy]
            elif (not camera or name in ('camera-blends', 'camera-clips', 'camera-clips-axial', 'camera-individual')) and peak > 1:
                raise RuntimeError(f'{name} {labels[index//3]} frame {index} peak error {peak}')
            metrics.append((int(error.any(axis=1).sum()), peak, float(error.mean())))

        capture(folder, host, frames, 0, inspect_frame=lambda i, b: reference.write(b),
                expected_filters=expected, expected_blends=blends_used)
        reference.seek(0)
        _, report = capture(folder, project, frames, draws, inspect_frame=inspect,
                            expected_filters=expected, expected_blends=blends_used, expected_fallbacks=fallbacks)
    if samples:
        clip_ties(folder, host, frames, samples)
        report["native_depth_ties"] = sum(len(xy) for xy, _, _ in samples.values())
    changes, peaks, errors = zip(*metrics)
    if camera:
        report["per_case"] = [
            dict(label=label, changed_pixels=sum(changes[i:i+3]), pixels_above_one=sum(above_one[i:i+3]),
                 max_channel_delta=max(peaks[i:i+3]),
                 mean_abs_delta=sum(errors[i:i+3])/3)
            for i, label in zip(range(0, frames, 3), labels)
        ]
    print(json.dumps(dict(case=name, changed_pixels=sum(changes), pixels_above_one=sum(above_one),
                          max_channel_delta=max(peaks),
                          mean_abs_delta=sum(errors)/frames, **report)), flush=True)


def sparse(folder):
    # The same three parallel planes must retain the same color
    # when separated by vacant tracks, in either direction of submission.
    baseline = None
    for spacing, step in [(1, 1), (80, 1), (80, -1)]:
        project = stack(3, step, spacing).replace('透明度=98.00', '透明度=50.00')
        hashes, report = capture(folder, project, 3, 9, center=(128, 64, 32))
        if baseline is None:
            baseline = hashes
        if hashes != baseline:
            raise RuntimeError(f'Sparse depth mismatch, spacing {spacing}, order {step}')
        print(json.dumps(dict(case='sparse', spacing=spacing, step=step, **report)), flush=True)


def verify(folder, *, strict_clips=False):
    sparse(folder)
    paired(folder, 'individual', *parts(), False, 156)
    paired(folder, 'sparse-2d', *parts(spacing=80), False, 156)
    # Two overlapping planes share the host's deferred shadow queue for three frames.
    paired(folder, 'camera-individual', *parts(True), True, 69)
    paired(folder, 'camera-blends', *blends(), True, 78)
    paired(folder, 'camera-clips', *camera_clips(), True, 96, check_ties=not strict_clips)
    paired(folder, 'camera-clips-axial', *camera_clips(axial=True), True, 96)
    baseline = None
    transmission = .98**40
    center = tuple(round(255*(1-transmission)*transmission**k) for k in range(3))
    for step in [1, -1, 17]:
        hashes, report = capture(folder, stack(120, step), 3, 360, center=center)
        if baseline is None:
            baseline = hashes
        if hashes != baseline:
            raise RuntimeError(f'120-layer depth mismatch, order {step}')
        print(json.dumps(dict(case='depth120', step=step, **report)), flush=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, required=True)
    parser.add_argument('--strict-clips', action='store_true', help='Require a one-code match even at coplanar depth ties.')
    args = parser.parse_args()
    verify(args.profile.absolute(), strict_clips=args.strict_clips)
