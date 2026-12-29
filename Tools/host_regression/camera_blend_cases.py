"""Export Script2 blends under an AviUtl2 camera, with native draw receipts."""
import argparse
from pathlib import Path
import re
import tempfile

import numpy as np

from blend_cases import BODIES, MODES, TRI
from camera_draw_cases import fixture as camera_project
from standard_output import capture, check_profile


def draw(mode, prior=None, depth=0, body=None, force=False):
    # Tint just the second source so swapped translucent surfaces are detectable.
    first = '' if prior is None else f'obj.draw(-44,0,{prior[1]},1,{prior[0]}) '
    image = body or f'obj.draw(44,0,{depth},1,.68)'
    option = f"obj.setoption('blend','{mode}'" + (",'force')" if force else ")")
    return (first + "obj.effect('単色化','色',0xe05758) " + option + ' ' + image +
            " obj.setoption('blend','none')")


def triangles(z0, z1):
    return (BODIES[3].replace(',-60,0,', f',-60,{z0},')
            .replace('50,-50,0,', f'50,-50,{z0},').replace('40,70,0,', f'40,70,{z1},'))


OVERLAP = ("obj.drawpoly({{-80,-50,0,0,0},{80,-50,0,1,0},{80,50,0,1,1},{-80,50,0,0,1},"
           "{-40,-20,0,0,0},{120,-20,0,1,0},{120,80,0,1,1},{-40,80,0,0,1}},4,.6)")
TILES = OVERLAP.replace(",-20,0,", ",58,0,").replace(",80,0,", ",110,0,")
DIAGONAL = ("obj.drawpoly({{-80,-48,0,1,0,0,.6},{80,-48,0,0,1,0,.7},{80,48,0,0,0,1,.8},"
            "{-80,-48,0,0,0,1,.5},{80,48,0,0,1,0,.6},{-80,48,0,1,0,0,.7}},3,.8)")
DUPLICATE = "obj.drawpoly({" + TRI + "," + TRI + "},3,.8)"
MANY = ("local t={} for j=0,5 do for i=0,5 do local x,y,z=-96+i*32,-60+j*20,i*2+j "
        "t[#t+1]={x,y,z,.75,.22,.1,.7} t[#t+1]={x+23,y,z,.2,.7,.3,.6} "
        "t[#t+1]={x+11,y+16,z+2,.45,.32,.8,.4} end end obj.drawpoly(t,3,.8)")
SPARSE = MANY.replace("x+23", "x+17").replace("y+16", "y+9")
MULTI = (BODIES[3], triangles(18, 18), triangles(-18, -18), triangles(-40, 40),
         OVERLAP, TILES, DIAGONAL, DUPLICATE, MANY, SPARSE)


def batch_grid(n, quad):
    # Keep the same geometry at the limit and one primitive above it.
    start = (f"local t={{}} for k=0,{n-1} do local x,y,z=-144+18*(k%16),"
             "-80+18*math.floor(k/16),k%7 ")
    if quad:
        return (start + "t[#t+1]={x,y,z,0,0} t[#t+1]={x+16,y,z,1,0} "
                "t[#t+1]={x+16,y+16,z,1,1} t[#t+1]={x,y+16,z,0,1} end obj.drawpoly(t,4,.8)")
    return (start + "t[#t+1]={x,y,z,.75,.22,.1,.7} t[#t+1]={x+16,y,z,.2,.7,.3,.6} "
            "t[#t+1]={x+8,y+16,z,.45,.32,.8,.4} end obj.drawpoly(t,3,.8)")


AT_LIMIT = (batch_grid(128, False), batch_grid(64, True))
OVER_LIMIT = (batch_grid(129, False), batch_grid(65, True))


def expected(item, moving):
    if any(body in item for body in OVER_LIMIT):
        return 0
    return item.count('obj.draw')


def fixture(active, items, moving, solid, blend):
    txt = camera_project(active, items, moving, blend=blend)
    # Keep tint generation identical. Only draw() and drawpoly() are under test.
    if active:
        for item in items:
            if not expected(item, moving):
                txt = txt.replace(item + " assert(commits==1)", item + " assert(commits==0)")
        txt = txt.replace("obj.effect('単色化'", "original.effect('単色化'")
    txt = re.sub(r'(?m)^layer=(\d+)', lambda m: 'layer=' + str(1+int(m[1])), txt)
    # An off-centre marker keeps subtractive draws over black distinguishable
    # from a failed all-black export, without entering the tested region.
    size, x = (800, 0) if solid else (20, -260)
    return txt + (f"[2]\nlayer=0\nframe=0,{len(items)-1}\n[2.0]\neffect.name=図形\n"
                  f"図形の種類=四角形\nサイズ={size}\n色=8ccf48\n[2.1]\n"
                  f"effect.name=標準描画\nX={x}\nグループ制御=1\n")


def verify(folder, items, moving=False, solid=True, blend='通常', diagnostic=False):
    count = len(items)
    errors = {}
    peaks = []
    with tempfile.TemporaryFile(dir=folder) as ref:
        hashes, host = capture(folder, fixture(False, items, moving, solid, blend), count, 0,
                               expected_scripts=0, inspect_frame=lambda i, b: ref.write(b))
        if len(set(hashes)) < 4:
            raise RuntimeError('Blend controls inactive')
        ref.seek(0)

        def compare(i, data):
            a = np.frombuffer(ref.read(len(data)), 'u1')
            b = np.frombuffer(data, 'u1')
            delta = np.abs(np.subtract(a, b, dtype=np.int16)).reshape(-1, 3)
            peaks.append(int(delta.max()))
            if peaks[-1] > (1 if expected(items[i], moving) else 0):
                errors[i] = (peaks[-1], int((delta > 1).any(axis=1).sum()))

        _, bound = capture(folder, fixture(True, items, moving, solid, blend), count, 0,
                           expected_scripts=sum(expected(s, moving) for s in items),
                           expected_fallbacks=sum(expected(s, moving) == 0 for s in items), inspect_frame=compare)
    print(dict(moving=moving, solid=solid, blend=blend, host=host, bound=bound, exact=peaks.count(0),
               peak=max(peaks), over_one=sum(e[1] for e in errors.values())), flush=True)
    if errors:
        if diagnostic:
            print('Coplanar depth ties', errors, flush=True)
        else:
            raise RuntimeError(errors)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path)
    parser.add_argument('--limits', action='store_true', help='Test at and above both batch limits.')
    parser.add_argument('--coplanar', action='store_true',
                        help='Also report host depth-order changes as the camera orbits coincident planes.')
    args = parser.parse_args()
    check_profile(args.profile)
    for moving in (False, True):
        if args.limits:
            verify(args.profile, [draw(m, body=b) for b in AT_LIMIT + OVER_LIMIT for m in MODES[1:]], moving)
            continue
        depths = [-48, 48] if moving else [-48, 0, 48]
        images = [draw(m) for m in MODES]
        images += [draw(m, (a, 0), z) for a in (.6, 1) for z in depths for m in MODES]
        verify(args.profile, images, moving)
        if not moving:
            verify(args.profile, images, solid=False)
        polys = [draw(m, prior, body=body) for prior in (None, (.6, 48), (.6, -48))
                 for body in (BODIES[1], BODIES[2], BODIES[4]) for m in MODES[1:]]
        verify(args.profile, polys, moving)
        # A moving host can reverse these two coplanar primitive batches.
        # Keep reporting the original delta, and require physical order
        # controls below. All other batches keep the strict channel limit.
        ties = (BODIES[3], OVERLAP) if moving else ()
        verify(args.profile, [draw(m, body=b) for b in MULTI if b not in ties for m in MODES[1:]], moving)
        if ties:
            verify(args.profile, [draw(m, body=b) for b in ties for m in MODES[1:]], moving, diagnostic=True)
    if args.limits:
        raise SystemExit(0)
    verify(args.profile, [draw(m, force=f) for f in (False, True) for m in MODES], blend='加算')
    verify(args.profile, ["obj.setoption('blend','overlay') " + draw(m, (.6, 0), z)
                          for z in (-48, 0, 48) for m in MODES])
    from coplanar_order import scripts
    scripts(args.profile, modes=True)
    if args.coplanar:
        verify(args.profile, [draw(m, (a, 0)) for a in (.6, 1) for m in MODES], True, diagnostic=True)
        scripts(args.profile)
