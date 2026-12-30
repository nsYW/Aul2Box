"""Compare Aul2Box effect dispatch and the corresponding AviUtl2 calculations."""
import argparse
import json
from pathlib import Path
import re
import tempfile

import numpy as np

from layer_cases import example
from standard_output import DOCS, capture, check_profile

# Tests include differently sized inputs, partial opacity, a rotated square,
# a circle, overshoot and single-axis padding. Output is raw BGR8.
CASES = [
    ("pad", "'領域拡張','左',19,'上',7,'右',19,'下',7"),
    ("vertical", "'領域拡張','上',15,'下',15"),
    ("horizontal", "'領域拡張','左',11,'右',11"),
    ("crop", "'クリッピング','上',10,'下',10"),
    ("crop-both", "'クリッピング','左',12,'右',12,'上',7,'下',7"),
    ("flat", "'単色化','色',0x00aa66,'輝度を保持する',0"),
    ("mono", "'単色化','色',0x00aa66"),
    ("mono-explicit", "'単色化','色',0x8134ef,'輝度を保持する',1"),
    ("mono-flat-partial", "'単色化','色',0x8134ef,'輝度を保持する',0,'強さ',60"),
    ("mono-keep-partial", "'単色化','強さ',35.5,'色',0x00aa66,'輝度を保持する',1"),
    ("dim", "'色調補正','明るさ',50"),
    ("bright", "'色調補正','明るさ',150"),
    ("fraction", "'色調補正','明るさ',80.8"),
    ("white", "'色調補正','明るさ',200"),
    ("gain", "'色調補正','輝度',50,'彩度',50"),
    ("gain-fraction", "'色調補正','輝度',80.8,'彩度',80.8"),
    ("gain-high", "'色調補正','輝度',150,'彩度',150"),
    ("blur", "'ぼかし','範囲',14"),
    ("blur-odd", "'ぼかし','範囲',17,'縦横比',25"),
    ("blur-fraction", "'ぼかし','範囲',15.6,'縦横比',-65.5"),
    ("blur-fixed", "'ぼかし','サイズ固定',1,'縦横比',100,'範囲',32"),
    ("blur-fixed-y", "'ぼかし','範囲',21,'縦横比',-100,'サイズ固定',1"),
    ("blur-large", "'ぼかし','範囲',125,'縦横比',-23"),
    ("blur-fixed-large", "'ぼかし','サイズ固定',1,'範囲',201"),
    ("mosaic", "'モザイク','サイズ',13"),
    ("mosaic-even", "'モザイク','サイズ',20"),
    ("mosaic-large", "'モザイク','サイズ',200"),
    ("shift", "'色ずれ','ずれ幅',10,'角度',90"),
    ("shift-oblique", "'色ずれ','ずれ幅',17.32,'角度',13.25"),
    ("shift-zero", "'色ずれ','ずれ幅',0,'角度',0"),
    *[(f"shift-mode-{k}", f"'色ずれ','ずれ幅',10.5,'角度',90,'type',{k}") for k in range(6)],
    *[(f"direction-{i}", f"'方向ブラー','範囲',{a},'角度',{b}")
      for i,(a,b) in enumerate(((1,90),(30,90),(10,0),(10,45),(10,13.25),(16,-90),(40,180),(320,90),(10,120),(67,0),(270,45)))],
    ("polar-default", "'極座標変換'"),
    ("polar", "'極座標変換','中心幅',8"),
    ("polar-wide", "'極座標変換','中心幅',100"),
    ("mirror", "'ミラー','境目調整',-20"),
    ("mirror-default", "'ミラー'"),
    ("mask", "'マスク','サイズ',80,'type',1"),
    ("mask-odd", "'マスク','type',1,'サイズ',95"),
    ("radial", "'放射ブラー','範囲',10"),
    ("radial-xy", "'放射ブラー','範囲',13.25,'X',0,'Y',0"),
    ("radial-large", "'放射ブラー','範囲',45.6"),
    ("edge", "'境界ぼかし','範囲',32"),
    ("edge-aspect", "'境界ぼかし','範囲',35.25,'縦横比',80"),
    ("edge-y", "'境界ぼかし','範囲',12,'縦横比',-100"),
    ("edge-large", "'境界ぼかし','範囲',200"),
    ("clip-soft", "'斜めクリッピング','中心Y',10.25,'ぼかし',20.5"),
    ("clip-hard", "'斜めクリッピング','中心Y',-20"),
    ("clip-angle", "'斜めクリッピング','角度',-45"),
    ("clip-oblique", "'斜めクリッピング','角度',13.25"),
    ("clip-vertical", "'斜めクリッピング','角度',90"),
    ("gradient-top", "'グラデーション','color',0x2020ff,'no_color2',1,'中心Y',-80/9,'幅',40"),
    ("gradient-bottom", "'グラデーション','no_color',1,'color2',0xff2020,'幅',40,'中心Y',80/6"),
    ("gradient-both", "'グラデーション','color',0x00ff00,'color2',0x2200ff,'幅',20.7,'中心Y',5.7"),
    ("gradient-thin", "'グラデーション','color',0,'color2',0xffffff,'幅',0"),
    *[(f"bevel-{i}", f"'凸エッジ','幅',{w},'角度',{a},'高さ',{h}")
      for i,(w,a,h) in enumerate(((10,0,.8),(10,90,.8),(15,45,.8),(16.5,13.25,.6),(3,-75,1),(55,-180,.245),(2,30,.4)))],
    ("bevel-default", "'凸エッジ','幅',33,'高さ',.8"),
    *[(f"raster-{i}", f"'ラスター','横幅',{w},'高さ',{h},'周期',{p}")
      for i,(w,h,p) in enumerate(((35,5,1),(20,15,.7),(10,10,2),(50,10,.5),(60,80,1.25),
                                  (60,100,3),(5.6,10.3,1),(35,7,2),(7,80,0),(23,38,3.8)))],
    ("ripple", "'波紋','幅',40,'高さ',20,'速度',10"),
    *[(f"ripple-{i}", f"'波紋','中心X',{x},'中心Y',{y},'高さ',{h},'幅',{w},'速度',{p}")
      for i,(w,h,p,x,y) in enumerate(((40,20,0,50,70),(30,250,10,0,0),(50.5,20.7,15.6,3.2,6.8),
                                      (40,40,-10,-80,-110),(1,2,10,0,0),(40,20,100,0,0),
                                      (5,40,0,0,0),(30.56,70.18,17.23,41.23,-1.16)))],
    *[(f"lens-{i}", f"'レンズブラー','範囲',{r}") for i,r in enumerate((1,2.5,6,10,25,39,40,41,64,79,80,81,82,100))],
    *[(f"raster-v-{i}", f"'ラスター','横幅',{w},'高さ',{h},'周期',{p},'縦ラスター',1")
      for i,(w,h,p) in enumerate(((35,5,1),(20,15,.7),(10,10,2),(50,10,.5),(60,80,1.25),
                                  (60,100,3),(5.6,10.3,1),(35,7,2),(7,80,0),(23,38,3.8)))],
    ("raster-v-explicit", "'ラスター','横幅',36,'高さ',34,'周期',2.7,'ランダム振幅',0,'縦ラスター',1"),
    ("glow-default", "'発光','強さ',50,'拡散',23"),
    ("glow-explicit", "'発光','強さ',50,'拡散',28,'しきい値',80"),
    *[(f"glow-{i}", f"'発光','強さ',{s},'拡散',{r},'しきい値',{t},'サイズ固定',{fixed}")
      for i,(s,r,t,fixed) in enumerate(((30,5,0,0),(50,30,20,0),(42.35,35.5,15.2,0),(10,15,0,1),
                                       (40.56,46,0,1),(99,80,25,1),(120,125,5,0),(170,150,0,0),
                                       (101,223,0,0),(55,800,20,0),(500,55,3,0),(60,10,10,0)))],
    ('top',"'クリッピング','上',13.6"),
    ('right',"'クリッピング','右',27"),
    ('xy',"'クリッピング','左',11.49,'上',2.5,'下',35,'右',15"),
    ('left',"'領域拡張','左',15"),
    ('down',"'領域拡張','下',19.1"),
    ('pad-xy',"'領域拡張','右',32.5,'上',10,'下',5"),
    ('fill',"'領域拡張','左',30,'右',30,'塗りつぶし',1"),
    ('fill-xy',"'領域拡張','左',15,'上',27,'右',10,'下',8,'塗りつぶし',1"),
    ('zero',"'クリッピング','上',0"),
    ('symcrop',"'クリッピング','上',12.5,'下',12.5"),
    ('crop-all',"'クリッピング','左',29,'上',18,'右',31,'下',35"),
    ('crop-negative',"'クリッピング','左',-7.5,'上',-25,'右',21,'下',13"),
]


def bridge():
    # Run the implementation from the working tree without installing a new script.
    source = (DOCS.parents[1] / 'Script' / 'aul2box.lua').read_text(encoding='utf-8')
    def block(start):
        i = source.index('    ' + start)
        return source[i:source.index('\n    end', i)] + ' end'
    code = ' '.join(block(k) for k in ('function B.check_dispatch(', 'function render.submit(',
                                        'local function effect_args(', 'local function prepare_circle(', 'local function try_effect(', 'function render.effect('))
    code = ' '.join(line.partition('--')[0].strip() for line in code.splitlines())
    # Keep a receipt count in the test, not in the runtime. Present only after
    # a positive native receipt. A silent fallback cannot pass the export check.
    return ("local B,render,targets={},{},{gfx='GfxCore::Dispatch'} local raw_type,str_format=type,string.format "
            "function B.unbind(o) return o end local g=obj.module('GfxCore_GPU') local commits=0 "
            "local function resolve(k,o) return g end " + code +
            " local check=B.check_dispatch B.check_dispatch=function(...) "
            "local ok=check(...) if ok then commits=commits+1 end return ok end ")


def fixture(native, wide_lens=False):
    base = example('Builtin-Group').replace('0,179', f'0,{len(CASES)-1}')
    base = re.sub(r'(?m)^layer=(\d+)$', lambda m: f'layer={int(m[1])-1}', base)
    base = base.replace('X=-70.00', 'X=-140.00').replace('X=64.00', 'X=140.00')
    cmd = (bridge() + 'local function fx(...) render.effect(obj,...) end ') if native else 'local fx=obj.effect '
    cmd += ' '.join(f'{"if" if i==0 else "elseif"} obj.frame=={i} then fx({args})'
                    for i, (_, args) in enumerate(CASES)) + " end "
    # Make a transparent margin visible as a change in offset too.
    # Keep the source visible even with an 800-pixel glow margin. Wide
    # lenses need a centered view once their aperture exceeds the viewport.
    limit = 480 if wide_lens else 1500
    cmd += f"if obj.w<{limit} then obj.ox=obj.ox+(obj.w-186)/2 obj.oy=obj.oy+(obj.h-186)/2 end "
    if native:
        cmd += ("if commits==1 then obj.effect('GfxCore::Dispatch','token_str',"
                "'present@'..string.format('%.0f',obj.effect_id)) end")
    for i in (0, 1):
        base = base.replace(f'[{i}.1]', f'[{i}.1]\neffect.name=スクリプト制御\nスクリプト={cmd}\n[{i}.2]')
    return base


def verify(folder, wide_lens=False, matched=False):
    check_profile(folder)
    metrics = {}
    frames = len(CASES)
    with tempfile.TemporaryFile(dir=folder) as ref:
        def compare(i, b):
            a = np.frombuffer(ref.read(len(b)), dtype='u1')
            d = np.abs(np.subtract(a, np.frombuffer(b, dtype='u1'), dtype=np.int16)).reshape(-1, 3)
            metrics[CASES[i][0]] = dict(peak=int(d.max()), changed=int(d.any(axis=1).sum()), mae=float(d.mean()))

        hashes, host = capture(folder, fixture(False, wide_lens), frames, 0, inspect_frame=lambda i, b: ref.write(b),
                               expected_scripts=0)
        # A wide aperture uses several identical consecutive footprints.
        # Require the host to change across pitch boundaries in each batch.
        if len(set(hashes)) < (2 if wide_lens else frames - 2):
            raise RuntimeError("Unexpectedly repetitive control frames")
        timings = {}
        if matched:
            script = fixture(True, wide_lens).replace("render.effect(obj,...)", "obj.effect(...)")
            control, data = capture(folder, script, frames, 0, expected_scripts=0)
            if hashes != control:
                raise RuntimeError("Adding the unused bridge altered reference frames")
            timings["unbound"] = data
        ref.seek(0)
        _, stats = capture(folder, fixture(True, wide_lens), frames, 0, inspect_frame=compare, expected_scripts=2*frames)
    print(json.dumps(dict(metrics=metrics, host=host, gpu=stats, **timings)), flush=True)
    if any(v['peak'] > 1 for v in metrics.values()):
        raise RuntimeError('Differences exceed one BGR code value')


def lens_batches():
    # Keep a pair of exports below 270 MiB and each temporary script small.
    for start in range(1, 1001, 200):
        radii = list(range(start, start+200))
        if start == 1:
            radii += [100.5]
        if start == 801:
            radii += [1001, 2000]
        yield [(f"radius-{r}", f"'レンズブラー','範囲',{r}") for r in radii]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, required=True)
    sweep = parser.add_mutually_exclusive_group()
    sweep.add_argument('--lens-sweep', action='store_true', help='Compare integer apertures from 1 through 100')
    sweep.add_argument('--lens-wide-sweep', action='store_true',
                       help='Compare radii 1 through 1000 plus rounding and clamping, one JSON record per batch')
    parser.add_argument('--matched', action='store_true', help='Time an unused bridge with original effect calls')
    args = parser.parse_args()
    if args.lens_sweep:
        CASES[:] = [(f"radius-{r}", f"'レンズブラー','範囲',{r}") for r in range(1, 101)]
    if args.lens_wide_sweep:
        for batch in lens_batches():
            CASES[:] = batch
            verify(args.profile.absolute(), wide_lens=True, matched=args.matched)
    else:
        verify(args.profile.absolute(), matched=args.matched)
