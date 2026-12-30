"""Verify real Dispatch receipts and repeatability of suite-only wave/noise passes."""
import argparse
from pathlib import Path
import numpy as np

from effect_cases import bridge
from random_raster_cases import project
from standard_output import DOCS, capture


def fixture():
    source = (DOCS.parents[1]/'Script'/'aul2box.lua').read_text(encoding='utf-8')
    helpers = source[source.index('    local samplers={clip='):source.index('    function render.pixel(')]
    cases = (
        '"ノイズ","速度Y",-12,"周期X",20,"周期Y",.1,"しきい値",.4',
        '"ノイズ","type",2,"周期X",50,"周期Y",0,"しきい値",35,"速度Y",-12',
        '"ノイズ","type",3,"周期X",14.48,"周期Y",0,"強さ",80',
        '"ノイズ","速度X",3,"速度Y",1,"変化速度",1.5,"周期X",12,"周期Y",5,"しきい値",30',
        '"ノイズ","強さ",120,"周期X",3,"周期Y",3,"type",1,"mode",1',
        '"ノイズ","強さ",160,"周期X",3,"周期Y",3,"type",1',
        '"ラスター","横幅",50,"高さ",25,"周期",1,"ランダム振幅",1',
        '"ラスター","横幅",50,"高さ",25,"周期",1,"ランダム振幅",1,"縦ラスター",1',
    )
    code = bridge() + ' '.join(row.partition('--')[0] for row in helpers.splitlines())
    code += ' local cases={' + ','.join('{'+row+'}' for row in cases) + '} '
    code += """local n=obj.frame%#cases+1
        render.procedural(obj,unpack(cases[n])) assert(commits==1)
        if n==5 then
            render.procedural(obj,unpack(cases[7])) render.procedural(obj,unpack(cases[8]))
            assert(commits==3)
        end"""
    return project(code, 2*len(cases)), len(cases)


def verify(folder):
    scene, count = fixture()
    def inspect(i, frame):
        x = np.frombuffer(frame, '<f2').reshape(-1, 4)
        if not np.isfinite(x).all() or x[:,3].max() <= 0:
            raise ValueError(f'Invalid RGBA at frame {i}')
    def run():
        return capture(folder, scene, 2*count, 0, hf64=True, inspect_frame=inspect)[0]
    first = run()
    if first != run() or len(set(first[:count])) != count:
        raise RuntimeError('Duplicate or non-repeatable field')
    print(f'{count} field cases, {2*count} repeatable HF64 frames')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path)
    verify(parser.parse_args().profile)
