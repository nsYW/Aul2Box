"""Check camera ties against two physical depth orders, independently of host ties."""
import argparse
from pathlib import Path

import numpy as np

from standard_output import capture, check_profile


def distance(a, b):
    return np.abs(np.subtract(a, b, dtype=np.int16)).max(axis=-1)


def images(profile, project, count, **receipts):
    frames = np.empty((count, 360, 640, 3), dtype=np.uint8)

    def read(i, block):
        frames[i] = np.frombuffer(block, 'u1').reshape(frames.shape[1:])

    capture(profile, project, count, inspect_frame=read, **receipts)
    return frames


def verify_order(label, render, *, separated=False, interior=True):
    # Move only the later card. The two controls come from the unmodified
    # host. Pixels where the two orders look alike cannot identify a winner.
    near, far = render(False, -.125), render(False, .125)
    valid = distance(near, far) > 30
    if interior:
        # A finite Z shift moves a silhouette too. Require a one-pixel
        # neighbourhood that also distinguishes the two depth orders.
        inside = valid[:, 1:-1, 1:-1].copy()
        for y, x in ((0, 1), (2, 1), (1, 0), (1, 2)):
            inside &= valid[:, y:y+358, x:x+638]
        valid[:] = False
        valid[:, 1:-1, 1:-1] = inside
    votes = valid.sum(axis=(1, 2))
    if votes.sum() < 100 or not interior and not votes.all():
        raise RuntimeError((label, 'Inactive depth controls', votes))
    for z in ((0, -.125, .125) if separated else (0,)):
        actual = render(True, z)
        front, back = (far, near) if z > 0 else (near, far)
        wrong = (distance(actual, front) >= distance(actual, back)) & valid
        # The physically separated cases must match on the whole frame too.
        peak = int(distance(actual, front).max()) if z else None
        print(dict(test=label, z=z, frames=len(votes), samples=int(votes.sum()),
                   wrong=int(wrong.sum()), separated_peak=peak), flush=True)
        if wrong.any() or (peak and peak > 1):
            raise RuntimeError((label, z, wrong.sum(axis=(1, 2))))


def scripts(profile, modes=False):
    import camera_blend_cases as c

    def render(active, z):
        items = []
        if not modes:
            items = [c.draw('none', (.6, 0), z)] * 26
        else:
            # Distinct vertex colours make the two quads distinguishable
            # even when the input texture has a uniform interior.
            quads = ('obj.drawpoly({{-80,-50,0,1,0,0,.7},{80,-50,0,1,0,0,.7},'
                     '{80,50,0,1,0,0,.7},{-80,50,0,1,0,0,.7},'
                     '{-40,-20,Z,0,0,1,.7},{120,-20,Z,0,0,1,.7},'
                     '{120,80,Z,0,0,1,.7},{-40,80,Z,0,0,1,.7}},4,.8)').replace('Z', str(z))
            for m in c.MODES:
                items.extend((c.draw(m, (.6, 0), z),
                              c.draw(m, (.6, 0), body=f'obj.draw(36,0,{z},.92,.68,0,0,21)'),
                              c.draw(m, body=c.triangles(z, z)), c.draw(m, body=quads)))
        project = c.fixture(active, items, True, True, '通常')
        return images(profile, project, len(items), draws=0,
                      expected_scripts=sum(i.count('obj.draw') for i in items) if active else 0)

    verify_order('blends' if modes else 'orbit', render, separated=True, interior=modes)


def groups(profile, three=False, split=False):
    import group_coverage as g

    def render(active, z):
        project, labels, draws, filters = g.fixture('camera-split' if split else 'camera-base')
        frames = len(labels) * g.SPAN
        project = project.replace('透明度=0.00', '透明度=40.00')
        pose = 'X=14.00\nY=0.00\nZ='
        assert project.count(pose + '0.00') == 1
        project = project.replace(pose + '0.00', pose + str(z))
        if three:
            # Distinct centres force interleaved callback ordering during orbit.
            extra = project.split('[0]\n')[1].split('[1]\n')[0]
            extra = extra.replace('[0.', '[6.').replace('layer=3', 'layer=5')
            extra = extra.replace('1776c9', 'b7ff32').replace('X=-70.00', 'X=-110.00')
            extra = extra.replace('Z=0.00', f'Z={z*2}')
            project = project.replace('対象レイヤー数=2', '対象レイヤー数=3') + '[6]\n' + extra
            draws += frames
        if not active:
            project = g.native_control(project, frames, True)
        # A separate shadow is deferred by the host. Its two callbacks
        # per frame are counted but excluded from the split-order test.
        deferred = 2*g.SPAN if split and active else 0
        out = images(profile, project, frames, draws=draws-deferred if active else 0,
                     expected_group=active, expected_fallbacks=deferred, expected_filters=filters)
        return out[:2*g.SPAN] if split else out

    verify_order('split' if split else 'group3' if three else 'group2', render)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path)
    args = parser.parse_args()
    check_profile(args.profile)
    scripts(args.profile)
    scripts(args.profile, True)
    groups(args.profile)
    groups(args.profile, True)
    groups(args.profile, split=True)
