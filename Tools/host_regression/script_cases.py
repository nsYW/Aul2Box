"""Compare the Script2 ready-image bridge against the real host without installing a script."""
import argparse
import json
import re
import tempfile
from pathlib import Path

import numpy as np

from layer_cases import MODES, example
from standard_output import DOCS, capture, check_profile


def inline_present():
    # Exercise the actual present guard and pcall, using an inline Script Control.
    # This isolated profile has only GfxCore and Mesh3D, not the rest of the pack.
    lua = (DOCS.parents[1] / 'Script' / 'aul2box.lua').read_text(encoding='utf-8-sig')
    start = lua.index('local function request_present(host)')
    end = lua.index('\n    end', lua.index('function render.present(host)', start))
    code = ' '.join(line.split('--', 1)[0].strip() for line in lua[start:end].splitlines())
    return ('local render,targets,raw_type,str_format={},{gfx="GfxCore::Dispatch"},type,string.format '
            'local function resolve(k,o) if k=="gfx" then return o.module("GfxCore_GPU") end end '
            + code + ' end render.present(obj)')


# Exercise both original command types. Keep the same GPU effect on the
# reference object but let the host draw it without a final owner ID.
def gpu_pass(kind, submit):
    pre = "local g=obj.module('GfxCore_GPU'); "
    if kind == 'shader':
        args = ",'object',{'object'},{obj.w,obj.h,3,1,0,0,0,0,0,0,0,0,1,0,0,0,1,1,1,0,0,0,0,0},5,0,0,0"
        prepare = "g.prepare_shader('color_presets_gpu'" + args + (",obj.effect_id)" if submit else ")")
    else:
        prepare = "g.prepare_kawase_bloom(0.08,0.5,1.5,1.0,5,0.72,1,1,1)"
    suffix = "..'@'..string.format('%.0f',obj.effect_id)" if kind == 'bloom' and submit else ""
    return (pre + 'local t=' + prepare + "; obj.effect('GfxCore::Dispatch','token',t,'token_str',"
            "string.format('%.0f',t)" + suffix + ")")


def project(kind, submit):
    original = example('Camera-Pair' if kind == 'camera' else 'Builtin-Group')
    # Layer zero stays occupied. No automatic group should be created.
    base = re.sub(r'(?m)^layer=(\d+)$', lambda m: f'layer={int(m[1])-1}', original)
    frames = len(MODES) if kind == 'blend' else 9
    command = inline_present() if submit else 'obj.ox=obj.ox'
    if kind in ('shader', 'bloom'):
        command = gpu_pass(kind, submit)
    if kind == 'move':
        command = 'obj.ox=obj.frame*5; obj.oy=obj.frame*2; ' + command
    for n in (0, 1):
        extra = f'[{n}.3]\neffect.name=ぼかし\n範囲=10\n' if kind == 'downstream' else ''
        base = base.replace(f'[{n}.1]', f'[{n}.1]\neffect.name=スクリプト制御\nスクリプト={command}\n'
                                       f'{extra}[{n}.2]')
    if kind == 'blend':
        header, circle = base.split('[1]\n')
        base = header.replace('0,179', f'0,{frames-1}')
        for i, mode in enumerate(MODES):
            row = circle.replace('0,179', f'{i},{i}').replace('[1.', f'[{i+1}.')
            base += f'[{i+1}]\n' + row.replace('合成モード=通常', f'合成モード={mode}')
    else:
        base = base.replace('0,179', f'0,{frames-1}')
    return base, frames


def check(folder, kind, flat=None):
    control, count = project(kind, False)
    candidate, _ = project(kind, True)
    checks = dict(expected_blends=MODES if kind == 'blend' else (),
                  expected_filters=[('ぼかし', '範囲=10')] if kind == 'downstream' else ())
    fallback = 2 * count if kind == 'downstream' else 0
    stats = []
    with tempfile.TemporaryFile(dir=folder) as baseline:
        def compare(index, block):
            host = np.frombuffer(baseline.read(len(block)), dtype='u1')
            output = np.frombuffer(block, dtype='u1')
            delta = np.abs(np.subtract(host, output, dtype=np.int16)).reshape(-1, 3)
            stats.append((int(delta.any(axis=1).sum()), int(delta.max()), float(delta.mean())))

        native, _ = capture(folder, control, count, 0, inspect_frame=lambda i, b: baseline.write(b),
                            expected_scripts=0, **checks)
        baseline.seek(0)
        direct, counters = capture(folder, candidate, count, 0, inspect_frame=compare,
                                   expected_scripts=2*count-fallback, expected_fallbacks=fallback, **checks)
    changed, peaks, means = zip(*stats)
    print(json.dumps(dict(case=kind, changed_pixels=sum(changed), max_channel_delta=max(peaks),
                          mean_abs_delta=sum(means)/count, distinct_frames=len(set(direct)), **counters)), flush=True)
    if kind in ('shader', 'bloom') and native == flat:
        raise RuntimeError(f'{kind} did not affect the control image')
    if kind in ('move', 'camera') and len(set(native)) != count:
        raise RuntimeError(f'{kind} control did not move')
    if kind == 'camera':
        grouped, _ = capture(folder, example('Camera-Pair').replace('0,179', f'0,{count-1}'),
                             count, 2*count, expected_scripts=0)
        if direct != grouped:
            raise RuntimeError('Script camera path differs from automatic group')
    elif max(peaks) > int(kind == 'blend'):
        raise RuntimeError(f'{kind} differs from host at frame {peaks.index(max(peaks))}')
    return native


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, required=True)
    profile = parser.parse_args().profile.absolute()
    check_profile(profile)
    flat = check(profile, 'flat')
    for name in ('move', 'downstream', 'camera', 'blend', 'shader', 'bloom'):
        check(profile, name, flat)
