"""Compare AviUtl2's premultiplied RGBA16F output without the RGB8/DIB conversion."""
import argparse
import json
import re
from pathlib import Path
import tempfile

import numpy as np

from layer_cases import camera_clips, example, native_control
from standard_output import capture, check_profile

FRAME_WIDTH = 640


def compare(folder, name, control, active, frames, draws, repeats=0, *, scripts=None,
            active_repeats=0, labels=None, held=False, expected_blends=()):
    # Only one reference stream is kept. Read back each output frame immediately.
    changed = np.zeros(4, dtype=np.int64)
    peak = np.zeros(4)
    above = np.zeros(4, dtype=np.int64)
    ulps = np.zeros(4, dtype=np.int32)
    nonzero = partial = 0
    different_indices = []
    frame_errors = {}
    outlier_samples = []
    repeated = []
    controls = []
    reruns = []

    def decode(block):
        a = np.frombuffer(block, '<f2').reshape(-1, 4)
        if not np.isfinite(a).all():
            raise ValueError('Non-finite RGBA in '+name)
        return a

    def ordered(a):
        # Rank negative and positive binary16 values monotonically across zero.
        b = a.view('<u2').astype(np.int32)
        return np.where(b >= 32768, 32768 - b, b)

    with tempfile.TemporaryFile(dir=folder) as ref:
        def inspect(i, block):
            nonlocal partial, nonzero
            a, b = decode(ref.read(len(block))), decode(block)
            delta = a.view('<u2') != b.view('<u2')
            if delta.any():
                different_indices.append(i)
            changed[:] += delta.sum(axis=0)
            error = np.abs(a.astype(np.float32)-b)
            if delta.any():
                outliers = (error > 1 / 255).any(axis=1)
                count = int(outliers.sum())
                frame_errors[i] = dict(pixels=int(delta.any(axis=1).sum()),
                                       over_threshold=count,
                                       peak=float(error.max()))
                # Save sparse edge failures, without filling the report with
                # pixels from large native draw-order changes on a cut.
                if 0 < count <= 16 and len(outlier_samples) + count <= 256:
                    for pixel in np.flatnonzero(outliers):
                        y, x = divmod(int(pixel), FRAME_WIDTH)
                        outlier_samples.append(dict(frame=i, x=x, y=y,
                                                     host=a[pixel].tolist(),
                                                     plugin=b[pixel].tolist()))
            peak[:] = np.maximum(peak, error.max(axis=0))
            above[:] += (error > 1 / 255).sum(axis=0)
            ulps[:] = np.maximum(ulps, np.abs(ordered(a)-ordered(b)).max(axis=0))
            partial += int(np.count_nonzero((a[:, 3] > 0) & (a[:, 3] < 1)))
            nonzero += int(np.count_nonzero(b[:, 3]))

        original, _ = capture(folder, control, frames, 0, width=FRAME_WIDTH, hf64=True, inspect_frame=lambda i, b: ref.write(b),
                              expected_scripts=0 if scripts is not None else None, expected_blends=expected_blends)
        # Repeat the very same native project against the unmodified
        # reference. Never discard a sample or replace the reference with
        # a closer one if the camera changes the winning face on a tie.
        def baseline(i, block):
            a, b = decode(ref.read(len(block))), decode(block)
            err = np.abs(a.astype(np.float32)-b).max(axis=1)
            if err.max() > 1 / 255:
                outliers[i] = [int((err > 1 / 255).sum()), float(err.max())]

        ref.seek(0)
        actual, stats = capture(folder, active, frames, draws, width=FRAME_WIDTH, hf64=True, inspect_frame=inspect,
                                expected_scripts=scripts, expected_blends=expected_blends)
        if not partial or not nonzero or ref.read(1):
            raise ValueError(f'{name} has no useful alpha coverage or an unmatched frame')
        # AB, BA, AB ... avoids attributing drift from running all controls
        # first to the plugin. Keep both within-side and cross-side changes.
        for run in range(max(repeats, active_repeats)):
            for plugin in ((False, True) if run % 2 else (True, False)):
                if run >= (active_repeats if plugin else repeats):
                    continue
                ref.seek(0)
                outliers = {}
                hashes, _ = capture(folder, active if plugin else control, frames,
                                    draws if plugin else 0, width=FRAME_WIDTH, hf64=True, inspect_frame=baseline,
                                    expected_scripts=scripts if plugin or scripts is None else 0, expected_blends=expected_blends)
                if ref.read(1):
                    raise ValueError(f'{name} has an unmatched reference frame')
                row = dict(repeat=run+1, over_threshold=outliers,
                           differs_from_control=[i for i in range(frames) if hashes[i] != original[i]])
                if held:
                    row['changes'] = [i for i, value in enumerate(hashes) if value != hashes[0]]
                if plugin:
                    row['differs_from_first'] = [i for i in range(frames) if hashes[i] != actual[i]]
                    reruns.append(row)
                else:
                    repeated.append(hashes)
                    controls.append(row)
                    print(json.dumps(dict(control=name, **row)), flush=True)
    # Keep the first reference authoritative, including for --exact.
    # An exact repeat match identifies an alternative native drawing order.
    assert different_indices == [i for i in range(frames) if actual[i] != original[i]]
    result = dict(case=name, frames=frames, different_frames=len(different_indices),
                  different_indices=different_indices,
                  matching_repeat=[i for i in different_indices if any(seq[i]==actual[i] for seq in repeated)],
                  partial_alpha=partial, changed_rgba=changed.tolist(), peak_rgba=peak.tolist(),
                  above_1_over_255_rgba=above.tolist(),
                  ulp_rgba=ulps.tolist(), draws=stats['standard'], fallbacks=stats['fallback'])
    if scripts is not None:
        result['script_draws'] = stats['script']
    if frame_errors:
        result['frame_errors'] = frame_errors
    if outlier_samples:
        result['outlier_samples'] = outlier_samples
    if reruns:
        result['active_repeats'] = reruns
    if controls:
        result['control_repeats'] = controls
    if held:
        # Compare static images inside each export too. Two exports could
        # otherwise agree on a visible pop at an object boundary.
        result['host_changes'] = [i for i, h in enumerate(original) if h != original[0]]
        result['plugin_changes'] = [i for i, h in enumerate(actual) if h != actual[0]]
    if labels:
        indices = set(different_indices)
        for run in reruns + controls:
            indices.update(run['differs_from_control'])
        result['clip_cases'] = {i: labels[i//3] for i in sorted(indices)}
    print(json.dumps(result), flush=True)
    return result


def verify(folder, repeats=0, active_repeats=0):
    check_profile(folder)
    flat = example('Builtin-Group').replace('0,179', '0,2')
    yield compare(folder, 'flat', native_control(flat, 3, False), flat, 3, 6, repeats,
                  active_repeats=active_repeats)
    for axial in (True, False):
        scene, labels = camera_clips(axial)
        frames = 3 * len(labels)
        yield compare(folder, 'axis' if axial else 'tilted', native_control(scene, frames, True),
                      scene, frames, frames*2, repeats, active_repeats=active_repeats, labels=labels)


def verify_polygons(folder, repeats=0, active_repeats=0):
    from camera_draw_cases import POLYGONS, fixture
    check_profile(folder)
    draws = sum(cmd.count('obj.draw') for cmd in POLYGONS)
    for moving in (False, True):
        yield compare(folder, 'pan-polygons' if moving else 'static-polygons',
                      fixture(False, POLYGONS, moving), fixture(True, POLYGONS, moving),
                      len(POLYGONS), 0, repeats, scripts=draws, active_repeats=active_repeats)


def verify_depth(folder, repeats=0, active_repeats=0, *, offsets=(0, -.01, .01, -.10, .10)):
    check_profile(folder)
    for z in offsets:
        scene, labels = camera_clips(nested_z=z)
        frames = len(labels) * 3
        yield compare(folder, f'tilted-z{z:+.2f}', native_control(scene, frames, True),
                      scene, frames, frames*2, repeats, active_repeats=active_repeats, labels=labels)


def verify_sampling(folder, repeats=0, active_repeats=0):
    from camera_draw_cases import POLYGONS, IMAGES, options, fixture
    check_profile(folder)
    # Keep every case in its original slot. Shortening the timeline changes
    # the orbit, the texture footprint and the point-sampling boundaries.
    cases = POLYGONS + list(options()) + IMAGES
    draws = sum(cmd.count('obj.draw') for cmd in cases)
    for moving in (False, True):
        yield compare(folder, 'pan-sampling' if moving else 'static-sampling',
                      fixture(False, cases, moving), fixture(True, cases, moving),
                      len(cases), 0, repeats, scripts=draws, active_repeats=active_repeats)


def held_project(z, frames, cuts, continuous_group=False, continuous_cards=False):
    """Hold the nested index-24 camera still and restart only the clip pair."""
    source, labels = camera_clips(nested_z=z)
    start = 3 * labels.index('upper-11-nested')
    end = 3 * len(labels) - 1
    head, *blocks, camera = re.split(r'(?m)(?=^\[\d+\]\n)', source)
    span = f'frame={start},{start+2}\n'
    cards = [b for b in blocks if span in b]
    assert len(cards) == 3 and 'clipping.upper=1' in cards[1]
    track = 'X=-450.00,450.00,直線移動,0'
    assert track in camera and end == 47
    lens = camera.replace(track, f'X={-450+900*start/end:.8f}')
    items = []
    for first, following in zip(cuts, (*cuts[1:], frames)):
        for card in cards:
            group = 'effect.name=グループ制御\n' in card
            if (group and continuous_group) or (not group and continuous_cards):
                if first:
                    continue
                last = frames - 1
            else:
                last = following - 1
            items.append(card.replace(span, f'frame={first},{last}\n'))
    items.append(lens.replace(f'frame=0,{end}\n', f'frame=0,{frames-1}\n'))
    return head + ''.join(re.sub(r'(?m)^\[\d+([.\]])', lambda m: f'[{i}{m[1]}', b)
                          for i, b in enumerate(items))


def verify_holds(folder, repeats=0, active_repeats=0):
    check_profile(folder)
    for z in (0, .01, .10):
        scene = held_project(z, 48, (0, *range(24, 48, 3)))
        yield compare(folder, f'held-z{z:+.2f}', native_control(scene, 48, True), scene,
                      48, 96, repeats, active_repeats=active_repeats, held=True)


def verify_cuts(folder, repeats=0, active_repeats=0):
    check_profile(folder)
    for name, group, cards in [('continuous', True, True), ('group-held', True, False),
                               ('cards-held', False, True), ('all-restart', False, False)]:
        scene = held_project(0, 192, range(0, 192, 3), group, cards)
        yield compare(folder, name, native_control(scene, 192, True), scene,
                      192, 384, repeats, active_repeats=active_repeats, held=True)


def verify_offset_cuts(folder, repeats=0, active_repeats=0):
    """Distinguish a queue reorder from consistent differences in clip sampling."""
    check_profile(folder)
    for z in (-.01, .01, -.10, .10):
        scene = held_project(z, 192, range(0, 192, 3), continuous_cards=True)
        yield compare(folder, f'restart-z{z:+.2f}', native_control(scene, 192, True),
                      scene, 192, 384, repeats, active_repeats=active_repeats, held=True)


def stacked_clips(depth, mode='通常', z=0, *, frames=24):
    """Keep the index-24 lens and cards live across cuts of the innermost group."""
    template = held_project(z, frames, range(0, frames, 3), continuous_cards=True)
    head, *items, lens = re.split(r'(?m)(?=^\[\d+\]\n)', template)
    stack = []
    for item in items:
        if 'clipping.upper=1' in item:
            item = item.replace('合成モード=通常', f'合成モード={mode}')
        stack.append(re.sub(r'(?m)^layer=(\d+)$', lambda m: f'layer={int(m[1])+depth-1}', item))
    for layer in range(2, depth+1):
        # Alternate transforms so the clip pair stays in view.
        sign = 1 if layer % 2 else -1
        stack.append(f'[0]\nlayer={layer}\nframe=0,{frames-1}\n[0.0]\neffect.name=グループ制御\n'
                     f'対象レイヤー数={depth+3-layer}\nX={2*sign}\nY={-sign}\nZ軸回転={3*sign}\n')
    stack.append(lens.replace('対象レイヤー数=3\n', f'対象レイヤー数={depth+2}\n'))
    return head + ''.join(re.sub(r'(?m)^\[\d+([.\]])', lambda m: f'[{i}{m[1]}', b)
                          for i, b in enumerate(stack))


def verify_stacked_clips(folder, repeats=0, active_repeats=0, *, remaining=False):
    # Vary only the blend within each pose. Keep the four original cases
    # and names stable so older individual-frame measurements still apply.
    check_profile(folder)
    modes = {'通常': 'normal', '加算': 'add', '乗算': 'multiply', 'スクリーン': 'screen'}
    for depth, baseline, z in [(2, '通常', 0), (17, '加算', .1), (33, '乗算', -.1), (65, 'スクリーン', 0)]:
        for mode, label in modes.items():
            if (mode != baseline) != remaining:
                continue
            scene = stacked_clips(depth, mode, z)
            name = f'stacked-{depth}' + (f'-{label}' if remaining else '')
            yield compare(folder, name, native_control(scene, 24, True), scene,
                          24, 48, repeats, active_repeats=active_repeats, held=True,
                          expected_blends=() if mode == '通常' else (mode,))


def stress_stacked_clips(folder):
    """Hold each scene across 64 group starts and fail if any plugin frame changes."""
    from collections import Counter

    check_profile(folder)
    scenes = [(2, '加算', 0), (2, '乗算', 0), (2, 'スクリーン', 0), (2, '通常', 0),
              (17, '加算', .1), (65, 'スクリーン', 0)]
    frames = 192
    failed = False
    for depth, mode, z in scenes:
        scene = stacked_clips(depth, mode, z, frames=frames)
        hashes, report = capture(folder, scene, frames, 2*frames, width=FRAME_WIDTH, hf64=True,
                                 expected_blends=() if mode == '通常' else (mode,))
        common = Counter(hashes).most_common(1)[0][0]
        changed = [i for i, value in enumerate(hashes) if value != common]
        print(json.dumps(dict(depth=depth, mode=mode, z=z, changed=changed, report=report)), flush=True)
        failed |= bool(changed) or len(hashes) != frames
    if failed:
        raise SystemExit('Plugin changed within a static camera clip')


def verify_group_components(folder, repeats=0, active_repeats=0):
    """Hold both media objects and the camera, varying only the restarted group's transform."""
    check_profile(folder)
    cuts = range(0, 192, 3)
    template = held_project(0, 192, cuts, continuous_cards=True)
    def pose(x=0, y=0, angle=0, scale=100):
        return f'対象レイヤー数=2\nX={x}\nY={y}\nZ軸回転={angle}\n拡大率={scale}\n'
    full = pose(11, 5, 13, 95)
    if template.count(full) != len(cuts):
        raise ValueError('Unexpected nested group layout')
    for name, transform in [('identity', pose()), ('offset', pose(11, 5)),
                            ('rotation', pose(angle=13)), ('scale', pose(scale=95)), ('full', full)]:
        scene = template.replace(full, transform)
        yield compare(folder, 'restart-'+name, native_control(scene, 192, True), scene, 192, 384,
                      repeats, active_repeats=active_repeats, held=True)


CARD = "obj.draw(-95,10,0,.55,.7)"
POLYGON = ("obj.setoption('culling',1) "
           "obj.drawpoly({{-90,-64,0,0,0},{90,-64,0,1,0},{90,64,0,1,1},{-90,64,0,0,1}}) "
           "obj.setoption('culling',0)")


def verify_alpha_layers(folder, repeats=0, active_repeats=0):
    """Separate single-layer sampling errors from coplanar ordering errors."""
    from camera_draw_cases import fixture
    check_profile(folder)
    for name, body in [('alpha-card', CARD), ('alpha-polygon', POLYGON),
                       ('alpha-pan', CARD + ' ' + POLYGON), ('alpha-reverse', POLYGON + ' ' + CARD)]:
        cases = [body] * 72
        yield compare(folder, name, fixture(False, cases, True), fixture(True, cases, True),
                      len(cases), 0, repeats, scripts=len(cases)*body.count('obj.draw'),
                      active_repeats=active_repeats)


def verify_layer_ramp(folder, repeats=0, active_repeats=0):
    """Add one plane at a time so a rounding error can be traced to its first write."""
    check_profile(folder)

    def start(match):
        layer = int(match[1])
        return f'layer={layer}\nframe={max(0, layer - 2)},59'

    scene, count = re.subn(r'(?m)^layer=(\d+)\nframe=0,11$', start, example('Depth60'))
    if count != 61:
        raise ValueError('Expected one camera and sixty overlapping planes')
    control = re.sub(r'(?m)^layer=(\d+)$', lambda m: f'layer={int(m[1])-1}', scene)
    yield compare(folder, 'layer-ramp', control, scene, 60, sum(range(1, 61)), repeats,
                  active_repeats=active_repeats)


def verify_sweep(folder, repeats=0, active_repeats=0):
    from camera_draw_cases import fixture
    check_profile(folder)
    # Vary the texture footprint independently of camera motion. The second
    # sequence keeps the two cards coplanar throughout a full camera pan.
    sampling = [
        f"obj.setoption('sampler','{k}') obj.draw(-22,16,0,{s},.86,{a},0,{r}) obj.setoption('sampler')"
        for k in ('dot', 'clamp') for a in (0, 15, 45)
        for r in (0, 43, -43, 90) for s in (.43, .93, 2.)
    ]
    overlap = [CARD + ' ' + POLYGON] * 72
    for name, cases, moving in [('sampler-sweep', sampling, False), ('alpha-pan', overlap, True)]:
        yield compare(folder, name, fixture(False, cases, moving), fixture(True, cases, moving),
                      len(cases), 0, repeats, scripts=sum(c.count('obj.draw') for c in cases),
                      active_repeats=active_repeats)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, required=True)
    cases = parser.add_mutually_exclusive_group()
    cases.add_argument('--depth-offsets', action='store_true',
                       help='Probe equal depth and signed Z offsets of the nested tilted camera clip.')
    cases.add_argument('--wide-offsets', action='store_true',
                       help='Check the same camera clip with depth differences of 24 and 120 in either direction.')
    cases.add_argument('--sampling', action='store_true',
                       help='Measure Script2 camera draws including point and border sampling.')
    cases.add_argument('--clip-cuts', action='store_true',
                       help='Compare continuous clips with 64 restarted pairs under shared or restarted groups.')
    cases.add_argument('--offset-cuts', action='store_true',
                       help='Restart the group with parallel cards at small positive and negative Z offsets.')
    cases.add_argument('--stacked-clips', action='store_true',
                       help='Restart a camera clip inside 2 to 65 transformed groups with special blends.')
    cases.add_argument('--stacked-stress', action='store_true',
                       help='Check plugin stability across 64 group starts in each of six held scenes.')
    cases.add_argument('--stacked-matrix', action='store_true',
                       help='Test the 12 remaining group depth and clip blend combinations.')
    cases.add_argument('--group-components', action='store_true',
                       help='Restart the group alone with identity, translation, rotation, scale and the full pose.')
    cases.add_argument('--holds', action='store_true',
                       help='Hold the index-24 pose across clip pair boundaries and report within-run changes.')
    cases.add_argument('--layer-ramp', action='store_true',
                       help='Compare 1 through 60 translucent camera planes, adding one per frame.')
    cases.add_argument('--alpha-layers', action='store_true',
                       help='Export the same orbit with each layer alone and both submission orders.')
    cases.add_argument('--sweep', action='store_true',
                       help='Sweep sampler transforms and orbit two coplanar, partially opaque cards.')
    cases.add_argument('--polygons', action='store_true',
                        help='Measure Script2 camera polygons and chained draws instead of the layer fixtures.')
    parser.add_argument('--exact', action='store_true', help='Fail on any differing bit including signed zero')
    parser.add_argument('--host-repeats', type=int, default=0,
                        help='Extra native exports measured against the first export of each scene.')
    parser.add_argument('--active-repeats', type=int, default=0,
                        help='Repeat the plugin export and test every run against the first control.')
    parser.add_argument('--strict', action='store_true', help='Fail on any RGBA error above 1/255.')
    parser.add_argument('--stable', action='store_true',
                        help='Require identical plugin frames across cuts and repeated static exports.')
    args = parser.parse_args()
    if args.stacked_stress:
        if args.host_repeats or args.active_repeats or args.strict or args.exact:
            parser.error('--stacked-stress only checks stability within one plugin export per case')
        stress_stacked_clips(args.profile)
        raise SystemExit(0)
    if args.stable and not (args.holds or args.clip_cuts or args.group_components or args.offset_cuts or
                            args.stacked_clips or args.stacked_matrix):
        parser.error('--stable requires a static scene with cut points')
    if min(args.host_repeats, args.active_repeats) < 0:
        parser.error('Repeat count must be nonnegative')
    suite = verify
    if args.layer_ramp:
        suite = verify_layer_ramp
    elif args.depth_offsets:
        suite = verify_depth
    elif args.wide_offsets:
        from functools import partial
        suite = partial(verify_depth, offsets=(-24., 24., -120., 120.))
    elif args.polygons:
        suite = verify_polygons
    elif args.sampling:
        suite = verify_sampling
    elif args.clip_cuts:
        suite = verify_cuts
    elif args.offset_cuts:
        suite = verify_offset_cuts
    elif args.stacked_matrix:
        from functools import partial
        suite = partial(verify_stacked_clips, remaining=True)
    elif args.stacked_clips:
        suite = verify_stacked_clips
    elif args.group_components:
        suite = verify_group_components
    elif args.holds:
        suite = verify_holds
    elif args.alpha_layers:
        suite = verify_alpha_layers
    elif args.sweep:
        suite = verify_sweep
    results = list(suite(args.profile, args.host_repeats, args.active_repeats))
    runs = [run for row in results for kind in ('active_repeats', 'control_repeats')
            for run in row.get(kind, [])]
    # A held camera can jump on a cut even in an unmodified host export.
    # Report those differences as usual. Check temporal stability separately
    # from --strict/--exact, which always include every host comparison.
    if args.stable and any(row['plugin_changes'] or
                           any(run['changes'] or run['differs_from_first']
                               for run in row.get('active_repeats', [])) for row in results):
        raise SystemExit('Plugin output changed during a static scene or between exports')
    if args.strict and (any(any(row['above_1_over_255_rgba']) for row in results)
                        or any(run['over_threshold'] for run in runs)):
        raise SystemExit('RGBA16F error above 1/255')
    if args.exact and (any(row['different_frames'] or row.get('plugin_changes') or row.get('host_changes')
                           for row in results)
                       or any(run['differs_from_control'] for run in runs)):
        raise SystemExit('RGBA16F outputs differ')
