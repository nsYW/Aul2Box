"""Paired native/group exports of transformed clipping and nested image filters."""
import argparse
import json
import re
import tempfile
from pathlib import Path

import numpy as np

from draw_cases import SPAN, blocks, make_project
from layer_cases import MODES, example, native_control
from standard_output import capture, check_profile

FILTERS = (
    ('グラデーション', '角度=43'), ('特定色域変換', '変換前の色=ffad32'),
    ('クロマキー', '基準色=ffad32'), ('ルミナンスキー', '基準輝度=2500'),
    ('カラーキー', '基準色=ffad32'), ('エッジ抽出', '透明度エッジを抽出=1'),
    ('クリッピング', '左=37'), ('斜めクリッピング', '角度=34'),
    ('扇クリッピング', '範囲角=156'), ('リサイズ', '拡大率=83'),
    ('領域拡張', '左=38'), ('レンズブラー', '範囲=8'),
    ('放射ブラー', '範囲=26'), ('方向ブラー', '角度=75'),
    ('境界ぼかし', '範囲=12'), ('ノイズ除去', '範囲=3'),
    ('グロー', '強さ=52'), ('発光', '拡散=27'), ('閃光', '強さ=15'),
    ('拡散光', '拡散=19'), ('凸エッジ', '幅=11'),
    ('拡張色調補正', '彩度::ゲイン=32'), ('グラデーションマップ', '強さ=60'),
    ('ノイズ', 'シード=124'), ('波紋', '波紋数=2'), ('ラスター', '横幅=53'),
    ('極座標変換', '回転=31'), ('縁取り', 'サイズ=4'),
)

POSE_FILTERS = (
    ('振動', 'X=28'), ('座標', 'X=31'), ('拡大率', '拡大率=75'),
    ('透明度', '透明度=21'), ('回転', 'Z=22'), ('枠線', ''), ('ローテーション', ''),
    ('ドロップシャドウ', 'X=31\n影を別オブジェクトで描画=0'),
    ('画像ループ', '横回数=2\n縦回数=1\n個別オブジェクト=0'),
)

GROUP = 'effect.name=グループ制御\n対象レイヤー数=2\n'
POSE = 'X=11\nY=5\nZ軸回転=13\n拡大率=95\n'


def alpha_probe(profile):
    """Read the host's mixed-depth threshold at a point inside both cards."""
    check_profile(profile)
    samples = [0, .01, .02, .03, .04, .05, .06, .08, .1, .12, .15, .19, .2, .21, .24,
               .25, .3, .38, .39, .4, .41, .45, .49, .5, .51, .6, .75, .9, .99, 1, 1.01, 1.1, 1.5, 2, 5]
    project = fixture('camera-flat')[0]
    header, square = project.split('[0]\n')
    square, tail = square.split('[1]\n')
    base = header + '[1]\n' + tail.split('[3]\n')[0] + '[3]\n' + tail.split('[5]\n')[1].replace('[5.', '[3.')
    base = re.sub(r'frame=0,(11|3)\n', f'frame=0,{len(samples)-1}\n', base)
    for index, value in enumerate(samples):
        n = 0 if not index else index + 3
        row = square.replace('[0.', f'[{n}.').replace('frame=0,11', f'frame={index},{index}')
        section = f'[{n}]\n' + row.replace('透明度=0.00', f'透明度={value:.2f}')
        base = base + section if index else base.replace('[1]\n', section + '[1]\n')
    offset = (180 * 640 + 320) * 3
    reference = {}
    for key, project, draws in [('host', native_control(base, len(samples), True), 0),
                                ('group', base, len(samples)*2)]:
        colors = {}
        capture(profile, project, len(samples), draws,
                inspect_frame=lambda i, b: colors.update({samples[i]: list(b[offset:offset+3][::-1])}))
        print(json.dumps({key: colors}), flush=True)
        if key == 'host':
            reference = colors
        elif any(abs(a - b) > 1 for t in samples for a, b in zip(reference[t], colors[t])):
            raise RuntimeError('Native camera alpha threshold differs')


def blend_project():
    header, layers = example('Builtin-Group').split('[0]\n')
    source, child = layers.split('[1]\n')
    source = source.replace('[0.1]', '[0.1]\neffect.name=ぼかし\n範囲=12\n[0.2]')
    child = child.replace('X=64.00', 'X=14.00').replace('layer=2', 'layer=2\nclipping.upper=1\ncamera=0')
    pairs = [('通常', name) for name in MODES] + [(name, '通常') for name in MODES[1:]]
    project = header + f'[0]\nlayer=1\nframe=0,{SPAN * len(pairs) - 1}\n[0.0]\n' + GROUP + POSE
    for i, modes in enumerate(pairs):
        for layer, (body, mode) in enumerate(zip((source, child), modes), 2):
            block = i*2+layer-1
            body = re.sub(r'(?m)^layer=[12]$', f'layer={layer}', body)
            body = re.sub(r'(?m)^\[\d+\.', f'[{block}.', body)
            body = body.replace('0,179', f'{i*SPAN},{(i+1)*SPAN-1}')
            project += f'[{block}]\n' + body.replace('通常', mode).rstrip() + '\n'
    return project, ['/'.join(pair) for pair in pairs], 3 * len(pairs) * SPAN, [('ぼかし', '範囲=12')]


STACK_BLENDS = {
    'stacked': ('スクリーン', 'オーバーレイ', '加算', '差分'),
    'deep-stack': ('スクリーン', 'オーバーレイ', '加算', '差分'),
    'deep-explicit': ('スクリーン', 'オーバーレイ', '加算', '差分'),
    'deep-masks': ('乗算', '比較(明)', '輝度', '減算'),
    'deep-color': ('比較(暗)', '色差', '陰影', '明暗'),
}
EXPLICIT_STACKS = ('deep-explicit', 'deep-masks', 'deep-color')


def fixture(kind):
    """Return the project, per-span labels, total draw callbacks and required settings."""
    if kind in STACK_BLENDS:
        # The top layer is reserved for the automatic bridge. Exercise both
        # sides of its former 15-group cutoff with the same divided children.
        explicit = kind in EXPLICIT_STACKS
        project, labels, draws, filters = fixture('nested-explicit' if explicit else 'nested-parts')
        extra = {'stacked': 2, 'deep-masks': 32, 'deep-color': 64}.get(kind, 16)
        if kind == 'deep-color':
            # Pure white is neutral for the shadow blend.
            project = project.replace('effect.name=テキスト\n', 'effect.name=テキスト\n文字色=4b5e79\n')
        if kind in ('deep-masks', 'deep-color'):
            # Clip the blurred coverage image itself before clipping its children.
            project = project.replace('[0.2]', '[0.2]\neffect.name=斜めクリッピング\n角度=34\n[0.3]')
            filters.append(('斜めクリッピング', '角度=34'))
        project = re.sub(r'(?m)^layer=(\d+)$', lambda m: f'layer={int(m[1])+extra}', project)
        modes = iter(('通常', *STACK_BLENDS[kind]))
        project = re.sub('合成モード=通常', lambda m: '合成モード='+next(modes), project)
        for i in range(extra):
            project += (f'[{6+i}]\nlayer={extra-i}\nframe=0,{len(labels)*SPAN-1}\n'
                        f'[{6+i}.0]\neffect.name=グループ制御\n対象レイヤー数={3+i}\n'
                        f'X={1 if i%2 else -2}\nY=1\nZ軸回転={-3 if i%2 else 4}\n拡大率=99\n')
        if explicit:
            # An explicit mask contributes only coverage. Overlay on an empty
            # destination is black, so provide an independent midtone plate.
            project = re.sub(r'(?m)^layer=(\d+)$', lambda m: f'layer={int(m[1])+1}', project)
            plate = 6 + extra
            project += (f'[{plate}]\nlayer=1\nframe=0,{len(labels)*SPAN-1}\n'
                        f'[{plate}.0]\neffect.name=図形\n図形の種類=四角形\nサイズ=900\n色=376382\n'
                        f'[{plate}.1]\neffect.name=標準描画\n合成モード=通常\n')
            draws += len(labels) * SPAN
        return project, labels, draws, filters
    if kind == 'blends':
        return blend_project()
    if kind in ('tilt-upper', 'tilt-explicit', 'mask-upper', 'mask-explicit'):
        style, clip = kind.split('-')
        project, labels, draws, filters = fixture(clip)
        if style == 'tilt':
            project = project.replace('X=-70.00\nY=0.00\nZ=0.00',
                                      'X=-70.00\nY=0.00\nZ=68.00\nX軸回転=17\nY軸回転=-23\n中心Z=7')
        else:
            for n, (name, values) in enumerate([
                    ('マスク', 'サイズ=150'), ('フェード', 'イン=0.02\nアウト=0.02'),
                    ('ワイプ', 'イン=0.02\nアウト=0.02')], 2):
                header = f'[{n+1}]\n'
                project = project.replace(header, f'[{n}.1]\neffect.name={name}\n{values}\n' + header)
                filters.append((name, values.splitlines()[0]))
            draws += SPAN * len(labels)
            # The first fade and wipe samples can be fully transparent even in
            # the reference. Keep a fixed mark outside both the group and ROI.
            project += (f'[6]\nlayer=5\nframe=0,{SPAN*len(labels)-1}\n[6.0]\neffect.name=図形\n'
                        '図形の種類=四角形\nサイズ=12\n色=4c8fff\n[6.1]\neffect.name=標準描画\nX=284\nY=142\n')
        return project, labels, draws, filters
    if kind == 'camera-flat':
        project, labels, draws, filters = fixture('camera-base')
        project = project.replace('X=-450.00,450.00,直線移動,0\nY=-120.00', 'X=0\nY=0')
        return project, labels, draws, filters
    if kind in ('camera-apart', 'camera-depth', 'camera-static', 'camera-base'):
        project, labels, draws, filters = fixture('camera-split')
        if kind == 'camera-apart':
            project = project.replace('X=-70.00', 'X=-170.00').replace('X=14.00', 'X=159.00')
        elif kind == 'camera-depth':
            project = project.replace('X=14.00\nY=0.00\nZ=0.00', 'X=14.00\nY=0.00\nZ=-42.00')
        elif kind == 'camera-static':
            project = project.replace(POSE, '')
        else:
            for i, (name, values) in enumerate(filters, 2):
                project = project.replace(f'[{i}.1]\neffect.name={name}\n{values}\n', '')
            labels = ['start', 'middle', 'end']
            draws, filters = 2 * len(labels) * SPAN, ()
        return project, labels, draws, filters
    if kind in ('chain-upper', 'chain-explicit'):
        # Three masks of different sizes. The last, fully opaque red
        # layer must never inherit the alpha of the whole framebuffer.
        upper = kind == 'chain-upper'
        project, labels, _, filters = fixture('upper' if upper else 'explicit')
        project = project.replace('対象レイヤー数=2', '対象レイヤー数=4')
        if not upper:
            project = project.replace('\nlayer=3\n', '\nlayer=3\nclipping=1\n')
        for index in (6, 7):
            mark = 'clipping.upper=1\ncamera=0\n' if upper else ('clipping=1\n' if index == 6 else '')
            color, x, size = ('53cd4a', 2, 147) if index == 6 else ('e01925', -8, 218)
            project += (f'[{index}]\nlayer={index-2}\n{mark}frame=0,{len(labels)*SPAN-1}\n'
                        f'[{index}.0]\neffect.name=図形\n図形の種類=四角形\n色={color}\nサイズ={size}\n'
                        f'[{index}.1]\neffect.name=標準描画\nX={x}\nY=-14\nZ軸回転=-12\n'
                        'グループ制御=1\n合成モード=通常\n')
        # AviUtl reuses the middle A8 pass for adjacent upper clips.
        return project, labels, (6 if upper else 4) * len(labels) * SPAN, filters
    if kind in ('source-upper', 'source-explicit'):
        project, labels, _, filters = fixture('parts-explicit')
        project = project.replace('clipping=1\n', '')
        project = re.sub(r'(?m)^layer=([12])$', lambda m: f'layer={3-int(m[1])}', project)
        if kind == 'source-upper':
            project = project.replace('\nlayer=2\n', '\nlayer=2\nclipping.upper=1\ncamera=0\n')
            # Only the divided upper media is invoked again in the A8 pass.
            draws = 96 * SPAN
        else:
            project = project.replace('\nlayer=1\n', '\nlayer=1\nclipping=1\n')
            draws = 50 * SPAN
        return project, labels, draws, filters
    if kind in ('group-upper', 'group-explicit', 'camera-split'):
        project, labels, draws, filters = fixture('split')
        project = project.replace('X=64.00', 'X=14.00')
        if kind == 'group-upper':
            project = project.replace('\nlayer=3\n', '\nlayer=3\nclipping.upper=1\ncamera=0\n')
            draws += 9 * SPAN
        elif kind == 'group-explicit':
            project = project.replace('\nlayer=2\n', '\nlayer=2\nclipping=1\n')
        else:
            project = re.sub(r'(?m)^layer=(\d+)$', lambda m: f'layer={int(m[1])+1}', project)
            camera = example('Camera-Pair').split('[2]\n')[1].replace('対象レイヤー数=2', '対象レイヤー数=3')
            project += '[5]\n' + camera.replace('0,179', f'0,{len(labels)*SPAN-1}').replace('[2.', '[5.')
        return project, labels, draws, filters
    if kind in ('nested-parts', 'nested-explicit', 'combined'):
        project, labels, draws, settings = fixture('parts-explicit' if kind == 'nested-explicit' else 'parts-upper')
        project = re.sub(r'(?m)^layer=(\d+)$', lambda m: f'layer={int(m[1])+1}', project)
        if kind == 'combined':
            project = project.replace('clipping.upper=1\ncamera=0\n', '')
            # Re-use the four child split chains under a group shadow.
            group_effect = '[5.1]\neffect.name=ドロップシャドウ\n影を別オブジェクトで描画=1\nX=21\n'
            # An inner group shadow does not double each child callback.
            draws = 50 * SPAN
        else:
            group_effect = ''
        project += f'[5]\nlayer=1\nframe=0,{len(labels)*SPAN-1}\n[5.0]\n' + GROUP + POSE + group_effect
        return project, labels, draws, settings
    if kind == 'split':
        division = ('オブジェクト分割', '横分割数=3\n縦分割数=2')
        tiles = ('画像ループ', '横回数=2\n縦回数=1\n個別オブジェクト=1')
        shadow = ('ドロップシャドウ', '影を別オブジェクトで描画=1\nX=21')
        filters = (division, tiles, shadow)
        rows = [(name, GROUP + POSE, [name + '\n' + params]) for name, params in filters]
        # Measured total across the three sections. A separate repeat
        # need not produce one callback for every configured tile.
        return make_project(rows, 'groups'), [row[0] for row in rows], 18 * SPAN, filters
    if kind in ('parts-upper', 'parts-explicit'):
        rows = blocks('split')
        project = make_project(rows, 'split').replace('X=64.00', 'X=14.00')
        project = project.replace('[0.1]', '[0.1]\neffect.name=ぼかし\n範囲=12\n[0.2]')
        if kind == 'parts-upper':
            project = project.replace('\nlayer=2\n', '\nlayer=2\nclipping.upper=1\ncamera=0\n')
        else:
            project = project.replace('\nlayer=1\n', '\nlayer=1\nclipping=1\n')
        filters = [('ぼかし', '範囲=12'), ('テキスト', '文字毎に個別オブジェクト=1')]
        for effect in dict.fromkeys(effect for _, _, chain in rows for effect in chain):
            filters.append(tuple(effect.split('\n', 1)))
        draws = (54 if kind == 'parts-upper' else 50) * SPAN
        return project, [row[0] for row in rows], draws, filters
    if kind in ('filters', 'pose'):
        filters = FILTERS if kind == 'filters' else POSE_FILTERS
        rows = [(name, GROUP + POSE, [(name + '\n' + params).rstrip()]) for name, params in filters]
        return make_project(rows, 'groups'), [row[0] for row in rows], 2 * len(rows) * SPAN, filters
    rows = [
        ('offset', GROUP + 'X=35\nY=-17\n', []),
        ('rotate', GROUP + POSE, []),
        ('animate', GROUP + 'X=11,34,直線移動,0\nZ軸回転=-23,5,直線移動,0\n', []),
        ('filtered', GROUP + POSE, ['色調補正\n明るさ=15']),
    ]
    filters = [('ぼかし', '範囲=12'), ('色調補正', '明るさ=15')]
    if kind in ('motion-upper', 'motion-explicit'):
        for label, body in [('move', 'obj.ox=obj.ox+obj.frame*2'),
                            ('spin', 'obj.rz=obj.rz+math.sin(obj.time*6)*16')]:
            item = ('スクリプト制御', 'スクリプト=' + body)
            filters.append(item)
            rows.append((label, GROUP + POSE, ['\n'.join(item)]))
        kind = kind.removeprefix('motion-')
    project = make_project(rows, 'groups').replace('X=64.00', 'X=14.00')
    project = project.replace('[0.1]', '[0.1]\neffect.name=ぼかし\n範囲=12\n[0.2]')
    if kind in ('upper', 'double', 'sparse'):
        project = project.replace('\nlayer=3\n', '\nlayer=3\nclipping.upper=1\ncamera=0\n')
        if kind == 'double':
            project = re.sub(r'(?m)^layer=(\d+)$', lambda m: f'layer={int(m[1])+1}', project)
            project += f'[6]\nlayer=1\nframe=0,{len(rows)*SPAN-1}\n[6.0]\neffect.name=グループ制御\n'
            project += '対象レイヤー数=3\nX=17\nY=-15\nZ軸回転=11\n拡大率=87\n'
        if kind == 'sparse':
            project = project.replace('\nlayer=3\n', '\nlayer=82\n').replace('対象レイヤー数=2', '対象レイヤー数=81')
    else:
        project = project.replace('\nlayer=2\n', '\nlayer=2\nclipping=1\n')
    draws = (2 if kind == 'explicit' else 3) * len(rows) * SPAN
    return project, [row[0] for row in rows], draws, filters


def verify(profile, kind):
    check_profile(profile)
    project, labels, draws, filters = fixture(kind)
    fallbacks = 0
    if kind in ('camera-split', 'camera-depth', 'camera-apart', 'camera-static'):
        # A fourth span with one divided image is a positive control in
        # the same camera. The divided cards and separate repeats use
        # timeline priority on the common plane. Independent shadows
        # and their cards share the SDK camera queue.
        start = len(labels)*SPAN
        project, camera = project.split('[5]\n')
        camera = camera.replace(f'frame=0,{start-1}', f'frame=0,{start+SPAN-1}')
        single = project.split('[0]\n')[1].split('[1]\n')[0]
        single = single.replace('[0.', '[6.').replace(f'frame=0,{start-1}', f'frame={start},{start+SPAN-1}')
        group = project.split('[2]\n')[1].split('[3]\n')[0]
        group = group.replace('[2.', '[7.').replace(f'frame=0,{SPAN-1}', f'frame={start},{start+SPAN-1}')
        project += '[5]\n' + camera + '[6]\n' + single + '[7]\n' + group
        labels.append('single')
        # The independent shadow emits one camera callback for each card.
        draws += 6 * SPAN
    frames = len(labels) * SPAN
    metrics = {label: [0, 0] for label in labels}
    blends = MODES if kind == 'blends' else ()
    if kind in STACK_BLENDS:
        blends = STACK_BLENDS[kind]
    required = dict(expected_filters=filters, expected_blends=blends)
    coplanar = kind in ('camera-base', 'camera-split', 'camera-static', 'camera-apart')
    if coplanar:
        from coplanar_order import images
        # The two silhouettes are independent of depth order. Only their
        # actual intersection can legitimately differ from the host.
        overlap = np.ones((frames, 360*640), dtype=bool)
        for opacity in ('0.00', '15.00'):
            single = project.replace('透明度=' + opacity, '透明度=100.00', 1)
            control = images(profile, native_control(single, frames, True), frames, draws=0)
            overlap &= control.any(axis=-1).reshape(frames, -1)
    with tempfile.TemporaryFile(dir=profile) as reference:
        capture(profile, native_control(project, frames, kind.startswith('camera-')), frames, 0, **required,
                inspect_frame=lambda _, block: reference.write(block))
        reference.seek(0)

        def compare(i, block):
            a = np.frombuffer(reference.read(len(block)), 'u1')
            b = np.frombuffer(block, 'u1')
            if kind in EXPLICIT_STACKS:
                for label, image in (('host', a), ('plugin', b)):
                    if not np.any(image.reshape(-1, 3) != image[:3]):
                        raise RuntimeError(f'Only the backdrop is visible on frame {i} ({label})')
            delta = np.abs(np.subtract(a, b, dtype=np.int16)).reshape(-1, 3)
            if coplanar and (delta[~overlap[i]] > 1).any():
                raise RuntimeError(f'Changed pixels outside the coplanar intersection on frame {i}')
            metric = metrics[labels[i // SPAN]]
            metric[0] = max(metric[0], int(delta.max()))
            metric[1] += int(delta.any(axis=1).sum())

        _, stats = capture(profile, project, frames, draws, **required, inspect_frame=compare,
                           expected_fallbacks=fallbacks, expected_group=True)
    print(json.dumps(dict(kind=kind, **stats, metrics=metrics), ensure_ascii=False), flush=True)
    if kind == 'camera-base':
        # Keep the native delta above for diagnosis. The host swaps these
        # cards mid-orbit. Test the timeline order using two separated controls.
        from coplanar_order import groups
        groups(profile)
        groups(profile, three=True)
    if kind == 'camera-split':
        from coplanar_order import groups
        groups(profile, split=True)
    if kind != 'camera-base':
        strict = labels[2:] if coplanar and kind != 'camera-split' else labels
        if any(metrics[name][0] > 1 for name in strict):
            raise RuntimeError('Group draw differs from native output')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path)
    cases = ('upper', 'explicit', 'filters', 'blends', 'pose', 'double', 'sparse', 'stacked', 'deep-stack',
             'split', 'parts-upper', 'parts-explicit', 'nested-parts', 'nested-explicit', *EXPLICIT_STACKS, 'combined',
             'source-upper', 'source-explicit', 'group-upper', 'group-explicit', 'camera-split',
             'chain-upper', 'chain-explicit', 'motion-upper', 'motion-explicit',
             'tilt-upper', 'tilt-explicit', 'mask-upper', 'mask-explicit',
             'camera-apart', 'camera-depth', 'camera-static',
             'camera-flat', 'camera-base')
    parser.add_argument('--only', choices=cases + ('alpha',))
    args = parser.parse_args()
    for case in [args.only] if args.only else cases:
        if case == 'alpha':
            alpha_probe(args.profile.absolute())
        else:
            verify(args.profile.absolute(), case)
