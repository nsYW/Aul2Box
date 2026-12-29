"""Guard the approved Lua sections and compare additional built-in draw paths in AviUtl2."""
import argparse
import json
import re
import shutil
import tempfile
from pathlib import Path

import numpy as np

from layer_cases import example, native_control
from standard_output import capture, check_profile

ROOT = Path(__file__).resolve().parents[2]
SPAN = 4
FILTERS = ('簡易変形', 'メッシュ変形', 'ミラー', 'リール回転', '万華鏡', '画面外から登場')
INPUTS = ('集中線', 'カウンター', '扇型', '多角形')
GROUPS = ('', '色調補正\n明るさ=35', '単色化\n強さ=70', 'ぼかし\n範囲=10', 'モザイク\nサイズ=22',
          'シャープ\n強さ=90', '色ずれ\nずれ幅=12', 'ぼかし\n範囲=6|色調補正\n明るさ=16')
CASES = ('inputs', 'filters', 'split', 'groups', 'reader', 'sparse', 'basic', 'extra', 'weather', 'offscreen')


def audit_scripts():
    """Make changes in the final image contract visible when bundles are edited."""
    source = (ROOT / 'NativeSrc/Mesh3D/src/script_layers.hpp').read_text(encoding='utf-8-sig')
    filters, inputs = source.split('inline bool script_image_input(')
    for part, extension in ((filters, 'anm2'), (inputs, 'obj2')):
        names = re.findall(r'L"([^@"]+)@([^"]+)"', part)
        if not names or len(set(names)) != len(names):
            raise RuntimeError(f'Missing or duplicate {extension} sections')
        for title, bundle in names:
            legacy = bundle == 'ExEdit_Plus'
            folder = '[ExEdit_Plus]' if legacy else '[Aul2Box_Pack]'
            path = ROOT / 'Script' / folder / f'@{bundle}.{extension}'
            sections = re.split('(?m)^@', path.read_text(encoding='utf-8-sig'))[1:]
            (body,) = [s for s in sections if s.partition('\n')[0] == title]
            if not legacy and not re.search(r'\.render\.(?:present|final_pixel|final_compute)\b', body):
                raise RuntimeError(f'{title}: no final image bridge')
            if re.search(r'(?i)\b(?:draw|drawpoly|multi_object|drawtarget|framebuffer|billboard|'
                         r'layer:|setoption|render\.quads|load_material|external_map)', body):
                raise RuntimeError(f'{title}: verify image ownership before group submission')
            allowed = {
                ("集中線", "ExEdit_Plus"): {"ノイズ", "クリッピング", "ぼかし", "極座標変換"},
                ("扇型", "ExEdit_Plus"): {"斜めクリッピング", "ミラー"},
            }.get((title, bundle), {"領域拡張", "色調補正", "ぼかし"})
            for call in re.finditer(r'(?:obj\.effect\s*[(,]|_abfx\s*[(,]\s*obj,)\s*', body):
                literal = re.match(r'"([^"]+)"\s*[,)]', body[call.end():])
                if not literal or literal[1] not in allowed:
                    raise RuntimeError(f'{title}: unexpected nested effect')
        print(f'{extension} single-image sections checked: {len(names)}', flush=True)

    # Unlike the unconditional single-image cases, the entrance is accepted
    # only with a literal count of 1. Keep the direct draw in its else branch.
    anim = ROOT / 'Script' / '[ExEdit_Plus]' / '@ExEdit_Plus.anm2'
    entrance = anim.read_text(encoding='utf-8-sig').split('@画面外から登場\n', 1)[1].split('\n@', 1)[0]
    single, multi = entrance.split('\n\telse\n\t\tobj.effect()', 1)
    if ('--track2:数,' not in single or 'local n = obj.track2' not in single or 'if n < 2 then' not in single
            or re.search(r'obj\.(draw|setoption|copybuffer|load|effect\(\))', single) or 'obj.draw()' not in multi):
        raise RuntimeError('Verify entrance copy count before group submission')


def blocks(kind):
    """Produce rows (title, input, filters)."""
    flat = example('Builtin-Group')
    circle = flat.partition('[1.0]\n')[2].partition('[1.1]')[0]
    if kind == 'inputs':
        return [(n, f'effect.name={n}\n', []) for n in INPUTS]
    if kind == 'filters':
        return [(n, circle, [n + ('\n数=1' if n == '画面外から登場' else '')]) for n in FILTERS]
    if kind == 'extra':
        return [(n, circle, [n]) for n in ('枠線', 'ローテーション')]
    if kind == 'weather':
        return [(n, f'effect.name={n}\n単一オブジェクト化=1\n個数=64\n', []) for n in ('雪', '雨')]
    if kind == 'offscreen':
        return [('offscreen-blur', circle, ['オフスクリーン描画', 'ぼかし\n範囲=9']),
                ('offscreen-color', circle, ['色調補正\n明るさ=35', 'オフスクリーン描画'])]
    if kind in ('reader', 'sparse'):
        return [('フレームバッファ', 'effect.name=フレームバッファ\n', ['モザイク\nサイズ=19']),
                ('直前オブジェクト', 'effect.name=直前オブジェクト\n', ['色調補正\n明るさ=35']),
                ('周辺ボケ光量', 'effect.name=周辺ボケ光量\n半径=15\n光量=50\n', [])]
    if kind == 'basic':
        return [('フレームバッファ', 'effect.name=フレームバッファ\n', ['モザイク\nサイズ=19']),
                ('図形', circle, ['単色化\n強さ=70'])]
    if kind == 'groups':
        return [(s.replace('\n', ':'), 'effect.name=グループ制御\n対象レイヤー数=2\nX=11\nY=5\n'
                 'Z軸回転=13\n拡大率=95\n', s.split('|') if s else []) for s in GROUPS]
    split = 'オブジェクト分割\n横分割数=3\n縦分割数=2'
    tiled = '画像ループ\n横回数=2\n縦回数=1\n個別オブジェクト=1'
    shadow = 'ドロップシャドウ\n影を別オブジェクトで描画=1\nX=21'
    text = 'effect.name=テキスト\nサイズ=48\nテキスト=ABCD\n文字毎に個別オブジェクト=1\nオブジェクトの長さを自動調節=0\n'
    return [('split-shadow', circle, [split, shadow]),
            ('tiles-split', circle, [tiled, split]),
            ('text-shadow', text, [shadow]),
            ('text-split', text, [split])]


def make_project(rows, kind):
    groups = kind == 'groups'
    head, body = example('Builtin-Group').split('[1]\n', 1)
    if groups:
        head = head.replace('layer=1\n', 'layer=2\n') + '[1]\n' + body.replace('layer=2\n', 'layer=3\n')
    result = [head.replace('0,179', f'0,{len(rows)*SPAN-1}')]
    for slot, (_, source, filters) in enumerate(rows):
        i = slot + (2 if groups else 1)
        result.append(f'[{i}]\nlayer={1 if groups else 2}\nframe={slot*SPAN},{(slot+1)*SPAN-1}\n[{i}.0]\n{source}')
        for k, flt in enumerate(filters, 1):
            result.append(f'[{i}.{k}]\neffect.name={flt}\n')
        if not groups:
            output = body.partition('[1.1]\n')[2]
            if kind == 'basic':
                output = 'effect.name=基本出力\n合成モード=通常\n'
            result.append(f'[{i}.{len(filters)+1}]\n{output.rstrip()}\n')
    project = ''.join(result)
    return project.replace('\nlayer=2\n', '\nlayer=82\n') if kind == 'sparse' else project


def verify(folder, kind):
    rows = blocks(kind)
    frames = len(rows)*SPAN
    # Measured on 2.1.24. Do not multiply nominal part counts: some
    # splitters do not repeat the full downstream chain for every part.
    # Previous Object's producer requires host drawing. Weather
    # generators invoke an intermediate particle pass even when collected.
    draws = {'split': 50 * SPAN, 'reader': 5 * SPAN, 'sparse': 5 * SPAN,
             'weather': frames, 'offscreen': frames}.get(kind, 2 * frames)
    fallbacks = {'reader': SPAN, 'sparse': SPAN, 'weather': 2 * frames, 'offscreen': frames}.get(kind, 0)
    project = make_project(rows, kind)
    # The host snapshot verifier checks the first occurrence of a filter.
    # Later cases may reuse the effect with different settings.
    settings = {}
    for _, _, filters in rows:
        for item in filters:
            name, _, values = item.partition('\n')
            settings.setdefault(name, values)
    expected = list(settings.items())
    if kind == 'inputs':
        expected = [(n, '') for n in INPUTS]
    if kind == 'weather':
        expected = [(n, '単一オブジェクト化=1\n個数=64') for n, *_ in rows]
    if kind in ('reader', 'sparse', 'basic'):
        expected += [(n, '') for n, *_ in rows]
    if kind == 'basic':
        expected += [('基本出力', '')]
    if kind == 'split':
        expected += [('テキスト', '文字毎に個別オブジェクト=1')]
    check_profile(folder)
    if shutil.disk_usage(folder).free < 6 * 640 * 360 * frames + 128 * 1024**2:
        raise OSError('Insufficient space for draw comparison')
    metrics = {name: dict(peak=0, changed=0) for name, *_ in rows}
    with tempfile.TemporaryFile(dir=folder) as reference:
        hashes, _ = capture(folder, native_control(project, frames, False), frames, 0,
                            expected_filters=expected, inspect_frame=lambda i, b: reference.write(b))
        if kind == 'groups' and any(hashes[i] == hashes[0] for i in range(SPAN, frames, SPAN)):
            raise RuntimeError('An inner group image filter did not affect native output')
        reference.seek(0)

        def compare(i, block):
            row = metrics[rows[i//SPAN][0]]
            ref = np.frombuffer(reference.read(len(block)), 'u1')
            d = np.abs(np.subtract(np.frombuffer(block, 'u1'), ref, dtype=np.int16))
            row['peak'] = max(row['peak'], int(d.max()))
            row['changed'] += int(d.reshape(-1, 3).any(axis=1).sum())

        _, stats = capture(folder, project, frames, draws, inspect_frame=compare,
                           expected_filters=expected, expected_fallbacks=fallbacks)
    print(json.dumps(dict(kind=kind, **stats, metrics=metrics), ensure_ascii=False), flush=True)
    if any(row['peak'] > 1 for row in metrics.values()):
        raise RuntimeError('Unexpected draw deviation from native output')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, help='Run paired exports in a prepared isolated profile')
    parser.add_argument('--only', choices=CASES)
    options = parser.parse_args()
    audit_scripts()
    if options.profile:
        for case in ([options.only] if options.only else CASES):
            verify(options.profile.absolute(), case)
