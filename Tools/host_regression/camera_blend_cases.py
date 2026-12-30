"""Export Script2 blends under an AviUtl2 camera, with native draw receipts."""
import argparse
import csv
from pathlib import Path
import re
import stat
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


def batch_grid(n, quad, *, dense=False, instances=False):
    # Keep the same geometry at the limit and one primitive above it.
    start = (f"local t={{}} for k=0,{n-1} do local x,y,z=-144+18*(k%16),"
             "-80+18*math.floor(k/16),k%7 ")
    if dense:
        # Keep the maximum legal input in view, including its last row.
        cols, step = (96, 5) if quad else (192, 3)
        left, top = cols*step//2, ((n+cols-1)//cols)*step//2
        start = (f"local t={{}} for k=0,{n-1} do local x,y,z=-{left}+{step}*(k%{cols}),"
                 f"-{top}+{step}*math.floor(k/{cols}),k%7 ")
        w = step-1
        if instances:
            face = (f"{{{{0,0,0,0,0}},{{{w},0,0,1,0}},{{{w},{w},0,1,1}},{{0,{w},0,0,1}}}}" if quad else
                    "{{0,0,0,.75,.22,.1,.7},{2,0,0,.2,.7,.3,.6},{1,2,0,.45,.32,.8,.4}}")
            return (start + "local j=k*3 t[j+1],t[j+2],t[j+3]=x,y,z end "
                    f"assert(render.instances(obj,{face},t,.8))")
        if quad:
            return (start + f"t[#t+1]={{x,y,z,0,0}} t[#t+1]={{x+{w},y,z,1,0}} "
                    f"t[#t+1]={{x+{w},y+{w},z,1,1}} t[#t+1]={{x,y+{w},z,0,1}} end obj.drawpoly(t,4,.8)")
        return (start + "t[#t+1]={x,y,z,.75,.22,.1,.7} t[#t+1]={x+2,y,z,.2,.7,.3,.6} "
                "t[#t+1]={x+1,y+2,z,.45,.32,.8,.4} end obj.drawpoly(t,3,.8)")
    if quad:
        return (start + "t[#t+1]={x,y,z,0,0} t[#t+1]={x+16,y,z,1,0} "
                "t[#t+1]={x+16,y+16,z,1,1} t[#t+1]={x,y+16,z,0,1} end obj.drawpoly(t,4,.8)")
    return (start + "t[#t+1]={x,y,z,.75,.22,.1,.7} t[#t+1]={x+16,y,z,.2,.7,.3,.6} "
            "t[#t+1]={x+8,y+16,z,.45,.32,.8,.4} end obj.drawpoly(t,3,.8)")


AT_LIMIT = (batch_grid(128, False), batch_grid(64, True))
OVER_LIMIT = (batch_grid(129, False), batch_grid(65, True),
              batch_grid(512, False), batch_grid(256, True))
MAX_INPUT = (batch_grid(65535//3, False, dense=True), batch_grid(16384//4, True, dense=True))


def mixed_triangles():
    # One late change must invalidate the translated-face representation.
    # Exercise every field of every vertex, including the very last alpha.
    source = batch_grid(129, False)
    body, submit = source.rsplit(' obj.drawpoly', 1)
    for offset in (2, 1, 0):
        for column in range(1, 8):
            value = f'v[{column}]+9' if column <= 3 else f'1-v[{column}]'
            yield f'{body} local v=t[#t-{offset}] v[{column}]={value} obj.drawpoly{submit}'


def mixed_quads():
    # The 64th texture must be checked as strictly as the first, including
    # both UVs. Use multiple blends so a uniform source is still detectable.
    for count in (64, 65):
        body, submit = batch_grid(count, True).rsplit(' obj.drawpoly', 1)
        for offset in (3, 2, 1, 0):
            for column in range(1, 6):
                value = f'v[{column}]+4' if column <= 3 else f'1-v[{column}]'
                yield f'{body} local v=t[#t-{offset}] v[{column}]={value} obj.drawpoly{submit}'


def expected(item, moving):
    return item.count('obj.draw')


def fixture(active, items, moving, solid, blend):
    txt = camera_project(active, items, moving, blend=blend)
    # Keep tint generation identical. Only draw() and drawpoly() are under test.
    if active:
        txt = txt.replace("obj.effect('単色化'", "original.effect('単色化'")
    txt = re.sub(r'(?m)^layer=(\d+)', lambda m: 'layer=' + str(1+int(m[1])), txt)
    # An off-centre marker keeps subtractive draws over black distinguishable
    # from a failed all-black export, without entering the tested region.
    size, x = (800, 0) if solid else (20, -260)
    return txt + (f"[2]\nlayer=0\nframe=0,{len(items)-1}\n[2.0]\neffect.name=図形\n"
                  f"図形の種類=四角形\nサイズ={size}\n色=8ccf48\n[2.1]\n"
                  f"effect.name=標準描画\nX={x}\nグループ制御=1\n")


def installed_project(active, k, items, moving, solid, blend):
    txt, substitutions = re.subn(r'(?m)^effect.name=スクリプト制御\nスクリプト=.*$',
                                 f'effect.name=Camera{k}@QA_Camera\nGPU={int(active)}',
                                 fixture(False, items, moving, solid, blend))
    if substitutions != 1:
        raise ValueError("Expected exactly one camera script")
    return txt


def sequential_project(active, cases):
    # Consecutive spans with fresh camera and media objects. Each camera keeps
    # its original duration so track interpolation and obj.frame stay local.
    blocks = []
    start = 0
    for k, (items, moving, solid, blend, _) in enumerate(cases):
        txt = installed_project(active, k, items, moving, solid, blend)
        head, body = txt.split('[0]\n', 1)
        if not blocks:
            blocks.append(head)
        body = re.sub(r'(?m)^\[(\d+)(?=[.\]])',
                      lambda m: f'[{3*k+int(m[1])}', '[0]\n'+body)
        body, n = re.subn(rf'(?m)^frame=0,{len(items)-1}$',
                          f'frame={start},{start+len(items)-1}', body)
        if n != 3:
            raise ValueError('Missing media, camera or background span')
        blocks.append(body.rstrip()+'\n')
        start += len(items)
    return ''.join(blocks)


def verify(folder, items, moving=False, solid=True, blend='通常', diagnostic=False, *, compact=None,
           installed_id=None, plugin_first=False, pixels=None, sequence=None):
    def project(active, commands):
        if sequence is not None:
            return sequential_project(active, sequence)
        if installed_id is None:
            return fixture(active, commands, moving, solid, blend)
        return installed_project(active, installed_id, commands, moving, solid, blend)

    count = len(items)
    errors = {}
    peaks = []

    def export(active, inspect):
        commands = compact if active and compact is not None else items
        return capture(folder, project(active, commands), count, 0,
                       expected_scripts=sum(expected(s, moving) for s in items) if active else 0,
                       expected_fallbacks=sum(expected(s, moving) == 0 for s in items) if active else 0,
                       inspect_frame=inspect)

    with tempfile.TemporaryFile(dir=folder) as ref:
        first = export(plugin_first, lambda i, b: ref.write(b))
        ref.seek(0)

        def compare(i, data):
            a = np.frombuffer(ref.read(len(data)), 'u1')
            b = np.frombuffer(data, 'u1')
            delta = np.abs(np.subtract(a, b, dtype=np.int16)).reshape(-1, 3)
            peaks.append(int(delta.max()))
            if pixels is not None:
                case_id = installed_id if installed_id is not None else int(moving)
                pixels.append((case_id, i, peaks[-1], int(delta.any(axis=1).sum())))
            if peaks[-1] > (1 if expected(items[i], moving) else 0):
                errors[i] = (peaks[-1], int((delta > 1).any(axis=1).sum()))

        second = export(not plugin_first, compare)
        (hashes, host), (_, bound) = (second, first) if plugin_first else (first, second)
        if len(set(hashes)) < 4 or len(peaks) != count or ref.read(1):
            raise RuntimeError('Blend controls inactive or frame count mismatch')
    print(dict(moving=moving, solid=solid, blend=blend, host=host, bound=bound, exact=peaks.count(0),
               peak=max(peaks), over_one=sum(e[1] for e in errors.values())), flush=True)
    if errors:
        if diagnostic:
            print('Channel differences over one (peak, pixels)', errors, flush=True)
        else:
            raise RuntimeError(errors)


def regular_cases(include_ties=False):
    def case(items, moving=False, solid=True, blend='通常', diagnostic=False):
        return items, moving, solid, blend, diagnostic

    for moving in (False, True):
        depths = [-48, 48] if moving else [-48, 0, 48]
        images = [draw(m) for m in MODES]
        images += [draw(m, (a, 0), z) for a in (.6, 1) for z in depths for m in MODES]
        yield case(images, moving)
        if not moving:
            yield case(images, solid=False)
        polys = [draw(m, prior, body=body) for prior in (None, (.6, 48), (.6, -48))
                 for body in (BODIES[1], BODIES[2], BODIES[4]) for m in MODES[1:]]
        yield case(polys, moving)
        # A moving host can reverse these two coplanar primitive batches.
        # Keep reporting the original delta, and require physical order
        # controls below. All other batches keep the strict channel limit.
        ties = (BODIES[3], OVERLAP) if moving else ()
        yield case([draw(m, body=b) for b in MULTI if b not in ties for m in MODES[1:]], moving)
        if ties and include_ties:
            yield case([draw(m, body=b) for b in ties for m in MODES[1:]], moving, diagnostic=True)
    yield case([draw(m, force=f) for f in (False, True) for m in MODES], blend='加算')
    yield case(["obj.setoption('blend','overlay') " + draw(m, (.6, 0), z)
                          for z in (-48, 0, 48) for m in MODES])


def camera_script(cases):
    # AviUtl2 can load this once, instead of recompiling a project-sized
    # inline script every frame. Both arms run the same Script2 section.
    lines = []
    for k, (items, *_) in enumerate(cases):
        lines.extend((f'@Camera{k}', '--require:2003500', '--check@route:GPU,0',
                      'local original=obj local obj=obj',
                      'if route==1 or route==true then obj=require("aul2box").bind(original) end',
                      'assert(obj.getoption("camera_mode")==1)'))
        for i, cmd in enumerate(items):
            cmd = cmd.replace("obj.effect('単色化'", "original.effect('単色化'")
            lines.append(f'if obj.frame=={i} then {cmd} return end')
    return ('\r\n'.join(lines)+'\r\n').encode()


def run_installed(args):
    cases = list(regular_cases())
    content = camera_script(cases)
    scripts = args.profile / 'data' / 'Script'
    if scripts.resolve() != scripts or scripts.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise ValueError(scripts)
    target = scripts / '@QA_Camera.anm2'
    if args.write_camera_script:
        with target.open('xb') as f:
            f.write(content)
        return
    for file, expected_bytes in ((target, content),
                                 (scripts/'aul2box.lua', (Path(__file__).resolve().parents[2]/'Script'/'aul2box.lua').read_bytes())):
        if file.lstat().st_file_attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT or file.read_bytes() != expected_bytes:
            raise ValueError(f'Outdated camera fixture or library: {file}')
    pixels = [] if args.pixel_report else None
    if args.sequence:
        items = [item for row in cases for item in row[0]]
        verify(args.profile, items, plugin_first=args.plugin_first, pixels=pixels, sequence=cases)
        if pixels is not None:
            locations = [(k, i) for k, row in enumerate(cases) for i in range(len(row[0]))]
            pixels = [(*locations[i], peak, changed) for _, i, peak, changed in pixels]
    else:
        for k, row in enumerate(cases):
            verify(args.profile, *row, installed_id=k, plugin_first=args.plugin_first, pixels=pixels)
    write_report(args, pixels)


def write_report(args, pixels):
    if pixels is not None:
        with args.pixel_report.open('x', encoding='utf-8', newline='') as f:
            writer = csv.writer(f, lineterminator='\n')
            writer.writerow(('case', 'frame', 'peak_bgr', 'changed_pixels'))
            writer.writerows(pixels)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', required=True, type=Path)
    parser.add_argument('--limits', action='store_true', help='Test at and above both batch limits.')
    parser.add_argument('--mixed-input', action='store_true', help='Change one XYZ or RGBA field in the final triangle.')
    parser.add_argument('--mixed-quads', action='store_true', help='Change one XYZ or UV field on quad 64 or 65.')
    parser.add_argument('--max-input', action='store_true', help='Compare 65,535 triangle and 16,384 quad vertices per draw.')
    parser.add_argument('--camera-order', action='store_true',
                        help='Strictly compare coincident special blends using the SDK camera tie order.')
    parser.add_argument('--instances', action='store_true', help='Compare XYZ instances with the full native vertex lists.')
    parser.add_argument('--coplanar', action='store_true',
                        help='Also report host depth-order changes as the camera orbits coincident planes.')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--installed', action='store_true', help='Run the 744 regular frames as installed Script2 sections.')
    parser.add_argument('--sequence', action='store_true', help='Export all nine installed sections on one timeline.')
    mode.add_argument('--write-camera-script', action='store_true', help='Create @QA_Camera.anm2 once in an isolated profile.')
    parser.add_argument('--plugin-first', action='store_true', help='Run the plugin before its control.')
    parser.add_argument('--pixel-report', type=Path, help='Create a per-frame CSV. Batch case 0 is static and 1 is moving.')
    args = parser.parse_args()
    if args.sequence and not args.installed:
        parser.error('--sequence requires --installed')
    batch = (args.max_input, args.instances, args.limits, args.mixed_input, args.mixed_quads)
    if sum(batch) > 1 or (any(batch) and (args.camera_order or args.coplanar)):
        parser.error('Choose a single batch test without additional camera cases')
    if (args.plugin_first or args.pixel_report) and not (args.installed or any(batch)):
        parser.error('Choose --installed, --limits, --mixed-input, --mixed-quads, --max-input or --instances')
    if args.pixel_report and (args.pixel_report.exists() or not args.pixel_report.parent.is_dir()):
        parser.error('Provide a new pixel report path in an existing directory')
    if (args.installed or args.write_camera_script) and any((*batch, args.camera_order, args.coplanar)):
        parser.error("The installed fixture is for the regular cases only")
    check_profile(args.profile)
    if args.camera_order:
        items = [draw(m, body=b) for b in (BODIES[3], OVERLAP) for m in MODES[1:]]
        queue = [re.sub(r'obj\.drawpoly\((.+),([34]),([.0-9]+)\)', r"render.drawpoly(obj,\1,\2,\3,'camera')", item)
                 for item in items]
        assert all(item.count('render.drawpoly(') == 1 for item in queue)
        verify(args.profile, items, True, compact=queue)
        raise SystemExit(0)
    if any(batch):
        pixels = [] if args.pixel_report else None
        for moving in (False, True):
            if args.mixed_quads:
                verify(args.profile, [draw(MODES[1+i%4], body=b) for i,b in enumerate(mixed_quads())], moving,
                       plugin_first=args.plugin_first, pixels=pixels)
                continue
            if args.mixed_input:
                verify(args.profile, [draw(MODES[1], body=b) for b in mixed_triangles()], moving,
                       plugin_first=args.plugin_first, pixels=pixels)
                continue
            if args.max_input or args.instances:
                compact = None
                if args.instances:
                    compact = [draw(m, body=batch_grid(n, quad, dense=True, instances=True))
                               for n, quad in ((65535//3, False), (16384//4, True)) for m in MODES[1:5]]
                verify(args.profile, [draw(m, body=b) for b in MAX_INPUT for m in MODES[1:5]], moving,
                       compact=compact, plugin_first=args.plugin_first, pixels=pixels)
                continue
            if args.limits:
                verify(args.profile, [draw(m, body=b) for b in AT_LIMIT + OVER_LIMIT for m in MODES[1:]], moving,
                       plugin_first=args.plugin_first, pixels=pixels)
                continue
        write_report(args, pixels)
        raise SystemExit(0)
    if args.installed or args.write_camera_script:
        run_installed(args)
        raise SystemExit(0)
    for row in regular_cases(include_ties=True):
        verify(args.profile, *row)
    from coplanar_order import scripts
    scripts(args.profile, modes=True)
    if args.coplanar:
        verify(args.profile, [draw(m, (a, 0)) for a in (.6, 1) for m in MODES], True, diagnostic=True)
        scripts(args.profile)
