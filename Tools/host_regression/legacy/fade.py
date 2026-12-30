"""Compare the original #509 fade with both current branches on the two local hosts."""
import argparse
import csv
import sys
from pathlib import Path

import numpy as np

from host1 import init, project, render, target

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from layer_cases import example
from standard_output import capture

COUNT = 12
# Each case keeps at least one nonzero channel on every frame. Include
# overlapping ramps and both zero-duration branches without black padding.
CASES = [(.5, .5, 'ffffff'), (.28, 0, 'ec8040'), (0, .27, '38b8dc')]


def old(directory):
    text = init(directory, n=COUNT*len(CASES))
    script = directory / 'script'
    script.mkdir()
    raw = (project.parent / '[さつき]/@FIGURE.obj').read_bytes().decode('cp932')
    source = raw.replace('\r', '').split('\n@単色フェード\n', 1)[1].split('\n@', 1)[0]
    for i, (start, finish, color) in enumerate(CASES):
        (script / f'fade{i}.obj').write_text(source.replace('--color:0xffffff', f'--color:0x{color}'),
                                            encoding='cp932', newline='\r\n')
        text += (f'[{i}]\nstart={i*COUNT+1}\nend={(i+1)*COUNT}\nlayer=1\noverlay=1\ncamera=0\n'
                 f'[{i}.0]\n_name=カスタムオブジェクト\ntrack0={start:.2f}\ntrack1={finish:.2f}\n'
                 f'track2=0.00\ntrack3=0.00\ncheck0=0\ntype=0\nfilter=0\nname=fade{i}\nparam=color=0x{color};\n'
                 f'[{i}.1]\n_name=標準描画\nX=0.0\nY=0.0\nZ=0.0\n拡大率=100.00\n透明度=0.0\n回転=0.00\nblend=0\n')
    render(directory, text, timeout=25)


def modern(animation=False):
    pack = project / 'Script/[Aul2Box_Pack]'
    raw = (pack / '@Aul2Box_Classic.obj2').read_text('utf8')
    # Supply the exact fade branch as an inline effect. This isolates the
    # timing and compositing behavior from the object creation UI.
    section = raw.split('\n@旧図形\n', 1)[1].split('\n@', 1)[0]
    source = section.split('local function finite(x, lo, hi, fallback)', 1)[1].split('local size=finite(cg_size', 1)[0]
    source = 'local function finite(x, lo, hi, fallback) ' + ' '.join(
        line.strip() for line in source.splitlines() if not line.strip().startswith('--'))
    assert 'if shape==5 then' in source and 'obj.alpha=a' in source and '@' not in source
    params = 'cg_kind,cg_in,cg_out,cg_main=5'
    if animation:
        raw = (pack / '@Aul2Box_Motion.anm2').read_text('utf8')
        key = 'if km_type==6 and km_fd_fx==4 then'
        body = raw.split(key, 1)[1].split('\nif km_type==15 then', 1)[0]
        source = key + ' ' + ' '.join(
            line.strip() for line in body.splitlines() if not line.strip().startswith('--'))
        assert 'obj.alpha=motion' in source and source.endswith('end')
        # The default unmodified time path has no easing function.
        params = 'motion,km_type,km_fd_fx,km_fd_in,km_fd_out,km_fd_col=nil,6,4'
    head, card = example('Builtin-Group').split('[1]\n')[0].split('[0]\n')
    head = head.replace('video.width=640', 'video.width=320').replace('video.height=360', 'video.height=240')
    head = head.replace('video.rate=30', 'video.rate=60')
    card = card.replace('layer=1', 'layer=0').replace('X=-70.00', 'X=0.00').replace('Z軸回転=12.00', 'Z軸回転=0.00')
    for i, (start, finish, color) in enumerate(CASES):
        cmd = f'local {params},{start},{finish},0x{color} ' + source
        span = card.replace('0,179', f'{i*COUNT},{(i+1)*COUNT-1}').replace('[0.', f'[{i}.')
        head += f'[{i}]\n' + span.replace(f'[{i}.1]', f'[{i}.1]\neffect.name=スクリプト制御\nスクリプト={cmd}\n[{i}.2]')
    return head


def compare(directory, folder, output):
    rows = []
    with (directory / 'output.bgr').open('rb') as reference:
        def frame(i, block):
            a = np.frombuffer(reference.read(len(block)), 'u1').reshape(-1, 3)
            b = np.frombuffer(block, 'u1').reshape(-1, 3)
            if (a != a[0]).any() or (b != b[0]).any():
                raise ValueError(f'Frame {i} is not a full-screen uniform background')
            diff = np.abs(a.astype(np.int16)-b)
            rows.append([i, *CASES[i//COUNT], *a[0], *b[0], int(diff.any(axis=1).sum()), int(diff.max())])
        hashes, _ = capture(folder, modern(), COUNT*len(CASES), 0, width=320, height=240, inspect_frame=frame)
        assert not reference.read(1)
    animated, _ = capture(folder, modern(True), COUNT*len(CASES), 0, width=320, height=240)
    if hashes != animated:
        raise ValueError('Object and animation paths differ')
    for start in range(0, len(rows), COUNT):
        for k in (4, 7):
            if len({tuple(row[k:k+3]) for row in rows[start:start+COUNT]}) < 4:
                raise ValueError('Fade did not animate')
    with output.open('x', encoding='utf8', newline='') as f:
        writer = csv.writer(f, lineterminator='\n')
        writer.writerow('frame,in,out,color,v1_b,v1_g,v1_r,v2_b,v2_g,v2_r,changed_pixels,max_delta'.split(','))
        writer.writerows(rows)
    peak = max(row[-1] for row in rows)
    print(len(rows), 'frames, identical V2 branches, peak channel difference', peak)
    if peak > 1:
        raise ValueError('Unexpected fade timing or color difference')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('prefix')
    parser.add_argument('--profile', required=True, type=Path)
    args = parser.parse_args()
    work = target(args.prefix)
    old(work)
    compare(work, args.profile, work / 'comparison.csv')
