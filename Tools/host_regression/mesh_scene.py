"""Generate and compare short, standalone AviUtl2 scene-depth regression projects."""
from pathlib import Path
import argparse
import csv
import json
import math
import mmap
import struct

VIEWS = [(0, 0), (45, 12), (90, 0), (135, -18), (180, 0), (225, 25),
         (270, 0), (315, -28), (0, 72), (0, -72), (110, 44), (300, -50)]
W, H = 640, 360
DRAW = "標準描画\nX=0.00\nY=0.00\nZ=0.00\n拡大率=100.00\nグループ制御=1"


def model(idx, roughness=None):
    color, x, z, angle, rough = [
        ("fa3d18", -.40, .12, 24, .19), ("1684ff", .40, -.12, -27, .48)
    ][idx]
    source = ("Rounded Cube", "PBR Sphere")[idx]
    return (f"Mesh3D PBR Model\nWidth={W}\nHeight={H}\nModel Source={source}\nGround Mode=Off"
            f"\nCamera Scale (px/u)=151\nModel X={x}\nModel Y={.36 if idx else -.36}\nModel Z={z}\nRot Y={angle}\nBase Albedo={color}"
            f"\nMetallic=0.22\nRoughness={rough if roughness is None else roughness}"
            "\nSync Object Time=0\nSync AviUtl2 Camera=1\nDraw Mesh in AviUtl2=1")


def cameras(orbit):
    if orbit:
        with orbit.open(encoding="utf8") as src:
            for row in csv.DictReader(src):
                x, y, z, focal = (float(row[k]) for k in ("eye_x", "eye_y", "eye_z", "focal_px"))
                if not all(map(math.isfinite, (x, y, z, focal))) or focal <= 0:
                    raise ValueError("Invalid camera sample")
                fov = 0 if abs(focal - 1024) < .001 else math.degrees(2*math.atan(H/(2*focal)))
                yield x*256, -y*256, -z*256, fov
        return
    for yaw, pitch in VIEWS:
        y, p = map(math.radians, (yaw, pitch))
        d = 1024*math.cos(p)
        yield d*math.sin(y), -1024*math.sin(p), -d*math.cos(y), 45


# Positions and targets are in AviUtl2 pixels. The north pair straddles
# the old switch at abs(forward.y) == .995. The tips retain 0.01 px of yaw.
EXTREME_VIEWS = [
    ("pan", (86.25, -38.50, -1024, 86.25, -38.50, 0)),
    ("oblique", (563.20, 253.50, -881.75, -45.50, 39.25, 11.50)),
    ("north", (72.40, -1019, -72.40, 0, 0, 0)),
    ("north_high", (72.10, -1019, -72.10, 0, 0, 0)),
    ("north_tip", (24.01, -1024, 0, 24, 0, 0)),
    ("south_tip", (0, 1024, -0.01, 0, 0, 0)),
    ("south_oblique", (-0.03, 1024, 0.04, 0, 0, 0)),
    ("north_pole", (40, -1024, -22, 40, 0, -22)),
    ("south_pole", (0, 1024, 0, 0, 0, 0)),
]
EXTREME_ROLL = (0, 37.25, 180, -90)


def extreme_cases():
    return [(name, pose, roll) for name, pose in EXTREME_VIEWS for roll in EXTREME_ROLL]


def generate_extreme(path, editor_dir=None):
    """The free view stores one eye and target per scene, independent of the timeline."""
    cases = extreme_cases()
    count = generate(path, poses=cases)
    if editor_dir:
        editor_dir.mkdir(exist_ok=True)
        for name, _ in EXTREME_VIEWS:
            generate(editor_dir / f"{name}.aup2", poses=[c for c in cases if c[0] == name], swap=False)
    return count


# Deliberately put the timeline camera elsewhere in every editor fixture.
# At a pole even the height and direction match. Only X/Z disagree.
def pole_views():
    for name, y in (("north", -1024), ("south", 1024)):
        for i, (x, z, dy) in enumerate(((40, -22, 0), (-31.25, 17.5, 11.25),
                                        (89.75, 62.50, -37.5))):
            yield f"{name}_pan{i}", (x, y+dy, z, x, dy, z)
        for step in (-12.5, -0.01, 0, 0.01, 12.5):
            yield f"{name}_cross{step:+.2f}", (53.75+step, y, -33.50, 53.75, 0, -33.50)


def generate_poles(path, editor_dir):
    if editor_dir:
        editor_dir.mkdir(exist_ok=True)
    cases = []
    for name, pose in pole_views():
        group = [(name, pose, roll) for roll in EXTREME_ROLL]
        cases.extend(group)
        if not editor_dir:
            continue
        x, y, z, tx, ty, tz = pose
        other = (x-240, y, z+128, tx-240, ty, tz+128)
        fixture = editor_dir / f"{name}.aup2"
        generate(fixture, poses=[(name, other, roll) for roll in EXTREME_ROLL],
                 editor_pose=pose)
    return generate(path, poses=cases)


def generate(path, orbit=None, *, poses=None, swap=True, editor_pose=None):
    title = "Mesh3D Extreme" if poses else "Mesh3D PBR"
    lines = ["[project]", "version=2012300", "file=", "display.scene=0", "preview.scene=0",
             "[scene.0]", "scene=0", "name="+title, f"video.width={W}", f"video.height={H}",
             "video.rate=30", "video.scale=1", "audio.rate=48000", "cursor.frame=0", "cursor.layer=1",
             "preview.frame=0", "display.frame=0", "display.layer=0", "display.zoom=10000", "display.order=0"]
    if poses:
        lines.append("display.camera="+",".join(f"{v:.6f}" for v in (editor_pose or poses[0][1])))
    idx = frame = 0

    def add(layer, *items):
        nonlocal idx
        lines.extend((f"[{idx}]", f"layer={layer}", f"frame={frame},{frame}"))
        for i, item in enumerate(items):
            lines.extend((f"[{idx}.{i}]", "effect.name="+item))
        idx += 1

    a, b = model(0), model(1)
    pairs = [[a,b], [b,a], [a], [b], [model(0, .95)]]
    first = ("3Dモデル@Aul2Box_Model3D\n形式種別=PBR立方体\n自動回転=0\n基本色=e33c1a"
             "\n3Dカメラ直描=カメラ連動\nY回転=30.0")
    second = ("基本3D立体@Aul2Box_Model3D\n形状種別=トーラス\n自動回転=0\n3Dカメラ直描=カメラ連動")
    pairs.extend([[first,b], [b,first], [first,second], [second,first],
                  [first], [second], [first+"\n粗さ=0.95"]])
    bridge = a.replace("Mesh3D PBR Model","Mesh3D_HardwarePBR")+"\nAuto Spin (deg/s)=0"
    pairs.extend([[a,b], [b,a], [first,b], [b,first], [bridge,b], [b,bridge]])
    if poses:
        views = [(*pose, roll, 0) for _, pose, roll in poses]
        pairs = pairs[:2 if swap else 1]
    else:
        views = [(x, y, z, 0, 0, 0, 0, fov) for x,y,z,fov in cameras(orbit)]
        if orbit:
            pairs = pairs[:2]
    if not views:
        raise ValueError("Empty camera recording")
    for group, objects in enumerate(pairs):
        for x, y, z, tx, ty, tz, roll, fov in views:
            add(0, f"カメラ制御\nX={x:.2f}\nY={y:.2f}\nZ={z:.2f}"
                   f"\n目標X={tx:.2f}\n目標Y={ty:.2f}\n目標Z={tz:.2f}\n傾き={roll:.2f}"
                   f"\n視野角={fov:.2f}\n対象レイヤー数=2")
            for n, obj in enumerate(objects, 1):
                if poses:
                    obj += f"\nFree View Roll (deg)={roll:.2f}"
                draw = DRAW
                if group in (12,13):
                    draw += "\n透明度="+("45.00" if obj==a else "60.00")
                if group in (14,15) and obj==first:
                    draw += "\n透明度=35.00"
                add(n, obj, draw)
            frame += 1
    with path.open("xb") as out:
        out.write(("\n".join(lines)+"\n").replace("\n","\r\n").encode("utf8"))
    return frame


PAIRS = [(0, 1, "native"), (5, 6, "script_native"), (7, 8, "script_primitive"),
         (12, 13, "both_translucent"), (14, 15, "mixed_alpha"), (16, 17, "bridge_native")]
CONTROLS = [(0, 2, "sphere"), (0, 3, "cube"), (7, 9, "torus"), (7, 10, "script_cube"),
            (0, 12, "native_alpha"), (5, 14, "script_alpha"),
            (2, 4, "native_roughness"), (9, 11, "script_roughness")]


def chunks(raw, start, end):
    while start + 8 <= end:
        name, size = struct.unpack_from("<4sI", raw, start)
        start += 8
        if start + size > end:
            raise ValueError("Truncated AVI chunk")
        if name in (b"LIST", b"RIFF"):
            yield from chunks(raw, start + 4, start + size)
        else:
            yield name, start, size
        start += size + (size & 1)


def verify(raw, orbit=None, *, extreme=False, poles=False):
    import numpy as np

    if raw[:4] != b"RIFF" or raw[8:12] != b"AVI ":
        raise ValueError("Expected uncompressed RGB24 AVI")
    size = W * H * 3
    offsets = []
    format_ok = False
    for tag, pos, length in chunks(raw, 0, len(raw)):
        if tag == b"strf" and length >= 40:
            format_ok |= struct.unpack_from("<iiHHI", raw, pos + 4) == (W, H, 1, 24, 0)
        if tag in (b"00db", b"00dc"):
            if length != size:
                raise ValueError("Export 640x360 RGB24, no compression")
            offsets.append(pos)
    cases = ([(name, pose, roll) for name, pose in pole_views() for roll in EXTREME_ROLL]
             if poles else extreme_cases() if extreme else [])
    n = len(cases) if cases else sum(1 for _ in cameras(orbit))
    expected = (2 if orbit or cases else 18)*n
    if not n or not format_ok or len(offsets) != expected:
        raise ValueError(f"Expected {expected} RGB24 frames at 640x360, got {len(offsets)} frames")

    def frame(i):
        return np.frombuffer(raw, np.uint8, size, offsets[i]).reshape(-1, 3).astype(np.int16)

    def compare(a, b, name):
        changed, maximum = [], []
        for i in range(n):
            delta = np.abs(frame(a*n+i) - frame(b*n+i))
            changed.append(int(np.any(delta, axis=1).sum()))
            maximum.append(int(delta.max()))
        return dict(case=name, first_frames=[a*n+1, b*n+1], changed_pixels=changed, max_delta=maximum)

    if orbit or cases:
        pair = compare(0, 1, "poles" if poles else "extreme" if extreme else "recorded_orbit")
        blank = [i+1 for i in range(n) if np.ptp(frame(i)) == 0]
        moved = sum(not np.array_equal(frame(i-1), frame(i)) for i in range(1, n))
        if cases:
            distinct = len({raw[p:p+size] for p in offsets[:n]})
            return dict(passed=distinct == n and not blank and not any(pair["changed_pixels"]),
                        frames=len(offsets), poses=n, distinct=distinct, blank_frames=blank,
                        cases=cases, swaps=[pair])
        return dict(passed=bool(moved and not blank and not any(pair["changed_pixels"])),
                    frames=len(offsets), poses=n, changed_views=moved, blank_frames=blank, swaps=[pair])
    swaps = [compare(*pair) for pair in PAIRS]
    controls = [compare(*pair) for pair in CONTROLS]
    distinct = [len({raw[pos:pos+size] for pos in offsets[i:i+n]}) for i in range(0, len(offsets), n)]
    blank = [i+1 for i in range(len(offsets)) if np.ptp(frame(i)) == 0]
    passed = (not blank and min(distinct) == n and all(not any(x["changed_pixels"]) for x in swaps)
              and all(any(x["changed_pixels"]) for x in controls))
    return dict(passed=passed, frames=len(offsets), resolution=[W, H], yaw_pitch_degrees=VIEWS,
                blank_frames=blank, distinct_views=distinct, swaps=swaps, controls=controls)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    create = commands.add_parser("generate")
    create.add_argument("project", type=Path)
    mode = create.add_mutually_exclusive_group()
    mode.add_argument("--orbit", type=Path)
    mode.add_argument("--extreme", action="store_true")
    mode.add_argument("--poles", action="store_true")
    create.add_argument("--editor-dir", type=Path)
    check = commands.add_parser("verify")
    check.add_argument("avi", type=Path)
    mode = check.add_mutually_exclusive_group()
    mode.add_argument("--orbit", type=Path)
    mode.add_argument("--extreme", action="store_true")
    mode.add_argument("--poles", action="store_true")
    check.add_argument("--report", type=Path)
    args = parser.parse_args()
    try:
        if args.command == "generate":
            if args.editor_dir and not (args.extreme or args.poles):
                parser.error("--editor-dir requires --extreme or --poles")
            if args.poles:
                count = generate_poles(args.project, args.editor_dir)
            elif args.extreme:
                count = generate_extreme(args.project, args.editor_dir)
            else:
                count = generate(args.project, args.orbit)
            print(f"Generated {count} frames")
            return
        with args.avi.open("rb") as src, mmap.mmap(src.fileno(), 0, access=mmap.ACCESS_READ) as raw:
            result = verify(raw, args.orbit, extreme=args.extreme, poles=args.poles)
        if args.report:
            with args.report.open("x", encoding="utf8") as out:
                json.dump(result, out, indent=2)
                out.write("\n")
        print(json.dumps(result))
        if not result["passed"]:
            raise SystemExit(1)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
