"""Measure V1 #989 tint saturation without changing the transition's opacity."""
import argparse
import csv
from pathlib import Path

import numpy as np

from host1 import init, project, render, target


COLORS = [(0xe05758, 0x00aa66), (0x1776c9, 0x8134ef), (0x93d552, 0x252525)]
# t=0.5 leaves a visible image even above 100%. Vary strength and effect
# duration independently; every value fits the original controls.
CASES = [(0, 100), (50, 100), (100, 100), (99, 50), (100, 50),
         (100, 49), (100, 40), (100, 25), (100, 10), (100, 5), (100, 1)]


def build(directory: Path):
    text = init(directory, n=len(CASES)*len(COLORS))
    script = directory / 'script'
    script.mkdir()
    raw = (project.parent / '[テツ]/@フェード+α.scn').read_text('cp932')
    section = raw.split('\n@単色化\n', 1)[1].split('\n@', 1)[0]
    source = section[section.index('local t = '):]
    assert source.count('obj.getvalue("scenechange")') == 1
    source = source.replace('obj.getvalue("scenechange")', '0.5')
    controls = ','.join('{%d,%d}' % c for c in CASES)
    colors = ','.join('{0x%06x,0x%06x}' % c for c in COLORS)
    prefix = (f'local cfg=({{{controls}}})[(obj.frame%{len(CASES)})+1]\n'
              f'local pair=({{{colors}}})[math.floor(obj.frame/{len(CASES)})+1]\n'
              'local color=pair[2]\n'
              'obj.load("figure","背景",pair[1],100)\n')
    body = source.replace('obj.track0', 'cfg[1]').replace('obj.track1', 'cfg[2]')
    (script / 'probe_tint.obj').write_text(prefix+body, encoding='cp932', newline='\r\n')
    text += (f'[0]\nstart=1\nend={len(CASES)*len(COLORS)}\nlayer=1\noverlay=1\ncamera=0\n'
             '[0.0]\n_name=カスタムオブジェクト\ntrack0=0.00\ntrack1=0.00\ntrack2=0.00\ntrack3=0.00\n'
             'check0=0\ntype=0\nfilter=0\nname=probe_tint\n'
             '[0.1]\n_name=標準描画\nX=0.0\nY=0.0\nZ=0.0\n拡大率=100.00\n透明度=0.0\n回転=0.00\nblend=0\n')
    render(directory, text, timeout=25)


def measure(directory: Path):
    rows = []
    with (directory / 'output.bgr').open('rb') as f:
        for fill, tint in COLORS:
            colors = []
            for strength, pct in CASES:
                frame = np.frombuffer(f.read(320*240*3), 'u1').reshape(240, 320, 3)
                if (frame != frame[0, 0]).any():
                    raise ValueError('Nonuniform test frame')
                colors.append(tuple(map(int, frame[0, 0])))
                rows.append([f'{fill:06x}', f'{tint:06x}', strength, pct, strength*.5/pct*100, *colors[-1]])
            if len(set(colors[:4])) < 3:
                raise ValueError('V1 tint control did not animate')
            if len(set(colors[4:])) != 1:
                raise ValueError('V1 tint keeps changing above 100%')
            print(f'{fill:06x}', colors, 'saturated')
        if f.read(1):
            raise ValueError('Extra data')
    with (directory / 'comparison.csv').open('x', encoding='utf8', newline='') as f:
        writer = csv.writer(f, lineterminator='\n')
        writer.writerow(['fill', 'tint', 'strength', 'percent', 'amount', 'b', 'g', 'r'])
        writer.writerows(rows)
    return rows


def modern(directory: Path, profile: Path, rows):
    """Use the production strength expression, with a required GfxCore receipt."""
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    from effect_cases import bridge
    from layer_cases import example
    from standard_output import capture

    raw = (project / 'Script/[Aul2Box_Pack]/@Aul2Box_Transition.scn2').read_text('utf8')
    fx = raw.split('elseif tr_fd_fx==3 then', 1)[1].split('\n    else', 1)[0]
    fx = ' '.join(line.partition('--')[0].strip() for line in fx.splitlines())
    assert 'B.render.effect(obj,"単色化"' in fx
    head, card = example('Builtin-Group').split('[1]\n')[0].split('[0]\n')
    head = head.replace('video.width=640', 'video.width=320').replace('video.height=360', 'video.height=240')
    head = head.replace('video.rate=30', 'video.rate=60')
    card = card.replace('layer=1', 'layer=0').replace('X=-70.00', 'X=0.00').replace('Z軸回転=12.00', 'Z軸回転=0.00')
    controls = ','.join('{%d,%d}' % c for c in CASES)
    # Presenting the buffer directly here would bypass the fade opacity.
    for i, (fill, tint) in enumerate(COLORS):
        cmd = (bridge() + 'B.render=render local t=0.5 '
               f'local cfg=({{{controls}}})[obj.frame+1] '
               f'local tr_fd_tint,tr_fd_pct,tr_fd_col=cfg[1],cfg[2],0x{tint:06x} '
               f'obj.load("figure","背景",0x{fill:06x},100) ' + fx +
               " if commits~=1 and tr_fd_tint>0 then obj.load('figure','背景',0xff00ff,100) end "
               "obj.draw(0,0,0,1,1-t)")
        span = card.replace('0,179', f'{i*len(CASES)},{(i+1)*len(CASES)-1}').replace('[0.', f'[{i}.')
        head += f'[{i}]\n' + span.replace(f'[{i}.1]', f'[{i}.1]\neffect.name=スクリプト制御\nスクリプト={cmd}\n[{i}.2]')

    def frame(i, block):
        b = np.frombuffer(block, 'u1').reshape(-1, 3)
        if (b != b[0]).any() or not b[0].any() or (b[0, 0] > 120 and b[0, 1] == 0 and b[0, 2] > 120):
            raise ValueError(f'Unexpected output at frame {i}')
        d = np.abs(b.astype('i2') - rows[i][5:8])
        rows[i].extend([*map(int, b[0]), int(d.any(axis=1).sum()), int(d.max())])
    capture(profile, head, len(rows), 0, width=320, height=240, inspect_frame=frame)
    if not all(len(row) == 13 for row in rows):
        raise ValueError('Missing V2 frame')
    print('V2 peak', max(row[-1] for row in rows))
    with (directory / 'paired.csv').open('x', encoding='utf8', newline='') as f:
        writer = csv.writer(f, lineterminator='\n')
        writer.writerow('fill,tint,strength,percent,amount,v1_b,v1_g,v1_r,v2_b,v2_g,v2_r,changed_pixels,max_delta'.split(','))
        writer.writerows(rows)
    if any(row[-1] > 1 for row in rows):
        raise ValueError('V2 tint or fade differs by more than one channel level')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('prefix')
    parser.add_argument('--profile', type=Path)
    args = parser.parse_args()
    work = target(args.prefix)
    build(work)
    rows = measure(work)
    if args.profile:
        modern(work, args.profile, rows)
