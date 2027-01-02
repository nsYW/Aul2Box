"""Compile a private Script2 host, run native fixtures in fresh processes, compare direct calls with B.api."""
import argparse
import csv
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tempfile
import wave

import lua_api
import verify_all as verify

ROOT = lua_api.ROOT
HERE = ROOT / "Tools/native_api"
META = lua_api.META.read_text(encoding="utf-8")


def compile_host(work):
    vc = verify.find_vs_vcvars64() if not shutil.which("cl") else None
    setup = f'call "{vc}" >nul || exit /b 1\n' if vc else ""
    bat = work / "compile.cmd"
    bat.write_text("@echo off\n" + setup + 'cl /nologo /std:c++20 /O2 /EHsc /source-charset:.932 /execution-charset:utf-8 '
                   '/IThirdParty\\aviutl2_sdk /Fo"%TEMP%\\host.obj" /Fe"%TEMP%\\host.exe" '
                   'Tools\\native_api\\host.cpp user32.lib d3d11.lib dxgi.lib\n', encoding="mbcs")
    env = dict(os.environ, TEMP=str(work), TMP=str(work), TMPDIR=str(work))
    subprocess.run(["cmd.exe", "/d", "/c", str(bat)], cwd=ROOT, env=env, check=True)


def fixtures(path):
    (path / "粒子アニメ이션.txt").write_bytes((ROOT / "Examples/Particle-Orbit.txt").read_bytes())
    (path / "motion.anm2").write_text(
        "@other\nobj.draw()\n@move\n--track@shift:偏移,0,50,20\n--check0:启用,1\nobj.ox=shift\n",
        encoding="utf-8-sig")
    (path / "max.anm").write_bytes(b"obj.ox=8\n".ljust(32768))
    (path / "oversize.txt").write_bytes(b"obj.ox=8\n".ljust(32769))
    (path / "unsupported.txt").write_bytes(b"obj.ox=8\nobj.draw()\n")
    with (path / "camera.vmd").open("wb") as f:
        f.write(struct.pack("<30s20sIII", b"Vocaloid Motion Data 0002", b"Camera", 0, 0, 2))
        for i in (0, 30):
            f.write(struct.pack("<I7f24sIB", i, -15., i / 3., 2., 3., 0., .2, 0., bytes([20,107,20,107])*6, 45, 0))
    vmd = (path / "camera.vmd").read_bytes()
    (path / "endpoint.vmd").write_bytes(vmd[:58] + struct.pack("<I", 1) + vmd[62:123])
    (path / "camera 2.vmd").write_bytes(vmd[:66] + struct.pack("<f", -32.) + vmd[70:])
    with wave.open(str(path / "input.wav"), "wb") as f:
        f.setparams((1, 2, 48000, 0, "NONE", ""))
        f.writeframes(b"".join(struct.pack("<h", int(12000*math.sin(i*.056)*math.exp(-(i%24000)/2800)))
                               for i in range(144000)))
    (path / "triangle.obj").write_text("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n", encoding="ascii")
    (path / "path.svg").write_text('<svg width="64" height="64"><path d="M0 0L40 3L15 35Z"/></svg>', encoding="ascii")


    def attr(name, kind, data):
        return name + b"\0" + kind + b"\0" + struct.pack("<I", len(data)) + data

    channels = b"".join(b"beauty." + ch + b"\0" + struct.pack("<iiii", 1, 0, 1, 1)
                        for ch in (b"B", b"G", b"R"))
    header = (struct.pack("<II", 20000630, 2) + attr(b"channels", b"chlist", channels + b"\0")
              + attr(b"compression", b"compression", b"\0") + attr(b"dataWindow", b"box2i", bytes(16))
              + attr(b"displayWindow", b"box2i", bytes(16)) + attr(b"lineOrder", b"lineOrder", b"\0")
              + attr(b"pixelAspectRatio", b"float", struct.pack("<f", 1))
              + attr(b"screenWindowCenter", b"v2f", bytes(8))
              + attr(b"screenWindowWidth", b"float", struct.pack("<f", 1)) + b"\0")
    (path / "layers.exr").write_bytes(header + struct.pack("<QII3e", len(header)+8, 0, 6, .2, .5, .8))

    # Minimal ONNX Identity model. All protobuf sizes here fit in a single byte.
    def field(index, value):
        assert len(value) < 128
        return bytes((index * 8 + 2, len(value))) + value

    def tensor(name):
        shape = b"".join(field(1, bytes((8, d))) for d in (1, 3, 64, 64))
        return field(1, name) + field(2, field(1, b"\x08\x01" + field(2, shape)))

    node = field(1, b"x") + field(2, b"y") + field(4, b"Identity")
    graph = field(1, node) + field(2, b"test") + field(11, tensor(b"x")) + field(12, tensor(b"y"))
    (path / "test.onnx").write_bytes(b"\x08\x08" + field(7, graph) + field(8, b"\x10\x0d"))


    (path / "quad.obj").write_text("v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nf 1 2 3\nf 1 3 4\n", encoding="ascii")
    (path / "curve.svg").write_text('<svg width="80" height="52"><path d="M4 4Q8 16 29 8Z"/></svg>', encoding="ascii")
    (path / "tiny.onnx").write_bytes((path / "test.onnx").read_bytes().replace(b"\x08\x40", b"\x08\x08"))
    (path / "other.exr").write_bytes((path / "layers.exr").read_bytes().replace(b"beauty.", b"shaded."))


def routes():
    _, _, groups, exports = lua_api.catalog()
    paths = {}
    for family, methods in groups.items():
        for action, (owner, name) in methods.items():
            if (owner, name) in exports:
                paths.setdefault(owner, {})[name] = (family, action)
    for owner, name in exports:
        if name in lua_api.SPECIAL:
            paths[owner][name] = ("module", lua_api.SPECIAL[name])
    return paths


def run(work, binary, key, mode, dll=None, profile="base"):
    path = work / (key + "-" + mode)
    path.mkdir(exist_ok=True)
    fixtures(path)
    file = path / "run.lua"
    script = lua_api.LIBRARY.read_text(encoding="utf8")
    modules = dict(re.findall(r'{ key = "(\w+)",\s+mod = "(\w+)"', script))
    rows = [f'key="{key}"; unified={str(mode.endswith("new")).lower()}', 'routes={}']
    for name, (group, action) in routes()[key].items():
        rows.append(f'routes["{name}"]={{"{group}","{action}"}}')
    rows.append('obj={module=function(id) if id=="'+modules[key]+'" then return native end end}')
    rows.append('package.preload.aul2box=assert(loadstring([====['+script+']====]))')
    rows.append(f'profile="{profile}"')
    rows.append("particle_root=" + json.dumps(path.as_posix() + "/", ensure_ascii=False))
    extra = "\n".join((HERE / name).read_text(encoding="utf8") for name in ("gpu_cases.lua", "core_cases.lua"))
    cases = (HERE / "cases.lua").read_text(encoding="utf8")
    rows.append(cases.replace("-- Include GPU and CPU cases here", extra)
                .replace("-- Include shared core fixtures", (HERE / "core_fixtures.lua").read_text(encoding="utf8")))
    file.write_bytes("\n".join(rows).encode("utf8"))
    env = dict(os.environ, TEMP=str(path), TMP=str(path), TMPDIR=str(path))
    p = subprocess.run([work / "host.exe", dll or verify.find_luajit_dll(None), binary, file, key],
                       cwd=path, env=env, capture_output=True, timeout=90)
    if p.returncode:
        raise RuntimeError(f"{key}.{mode} rc={p.returncode:#x} {p.stderr[-420:]}")
    return path


HANDLES = {"vmd_load", "lut3d_create_identity", "lut3d_load_cube", "color_transfer_wasserstein",
           "edt_exact", "flow_dis_compute", "bvh_build"}
VOLATILE = re.compile(r"\b(ram_mb|vram_used_mb|vram_budget_mb)=([^,}]+)")


def canonical(key, name, value):
    """Compare identity by lifetime within each worker. Keep every non-handle return."""
    if key == "core" and (name in HANDLES or name.endswith("_create")):
        m = re.match(r"^\{1=(\d+),", value)
        if not m or not 0 < int(m[1]) < 2**53:
            raise ValueError(f"Invalid handle for {name}")
        return "{1=<valid>" + value[m.end(1):], "handle"
    if key == "core" and name == "wrap_handle":
        return value, "wrap"
    if key == "smartfx" and name == "get_capabilities":
        # The timer represents elapsed GPU work. All other capabilities remain exact.
        if not re.search(r"\bgpu_time_us=\d+(?=[,}])", value):
            raise ValueError(f"Missing or invalid GPU timing: {value}")
        return re.sub(r"\bgpu_time_us=\d+", "gpu_time_us=<elapsed>", value), "gpu-clock"
    if key == "perfopt" and name == "qpc_us":
        m = re.fullmatch(r"\{1=([^,]+),n=1\}", value)
        if not m or not 0 <= float(m[1]) < math.inf:
            raise ValueError("Invalid clock")
        return "<monotonic>", "clock"
    if key == "perfopt" and name == "get_metrics":
        def memory(match):
            if not 0 <= float(match[2]) < math.inf:
                raise ValueError("Invalid memory usage")
            return match[1] + "=<memory>"
        return VOLATILE.sub(memory, value), "metrics"
    return value, "exact"


def check_signature(cls, name, calls):
    # Keep the LuaLS hints (including optional arguments) aligned with exercised native calls.
    full = f"{cls}.{name}"
    declaration = re.search(r"^function " + re.escape(full) + r"\(([^)]*)\)", META, re.M)
    if not declaration:
        raise ValueError(f"No declaration for {full}")
    params = [p.strip() for p in declaration[1].split(",") if p.strip()]
    docs = META[META.rfind(") end", 0, declaration.start()):declaration.start()]
    optional = set(re.findall(r"^---@param (\w+)\?", docs, re.M))
    required = max((i for i, p in enumerate(params, 1) if p != "..." and p not in optional), default=0)
    for _, argc, *_ in calls:
        if int(argc) < required or (int(argc) > len(params) and "..." not in params):
            raise ValueError(f"{full} declaration does not accept {argc} arguments")


def records(path, key, profile="base"):
    results = {}
    for line in (path / "calls.tsv").read_text(encoding="ascii").splitlines():
        name, error, value, buffers, changed, argc = line.split("\t")
        if (error and profile != "edge") or "<pointer>" in value:
            raise ValueError(f"{key}.{name} SDK error or unchecked pointer")
        if error:
            canonical_value, kind = (error + "/" + value, "expected-error")
        else:
            canonical_value, kind = canonical(key, name, value)
        payload = [bytes.fromhex(chunk) for chunk in buffers.split(":") if chunk]
        if name == "save_png":
            png = (path / "frame.png").read_bytes()
            if not png.startswith(b"\x89PNG\r\n\x1a\n"):
                raise ValueError("PNG not written")
            payload.append(png)
        if name.startswith("prepare_") or name == "capture_view":
            if len(payload) != 1 or len(payload[0]) != 64 * 64 * 8:
                raise ValueError(f"{key}.{name} missing GPU frame")
        results.setdefault(name, []).append((kind, argc, canonical_value, changed, payload, value))
    if set(results) != set(routes()[key]):
        raise ValueError(f"{key} different exports: {set(results) ^ set(routes()[key])}")
    exports = lua_api.native_functions()
    for name, calls in results.items():
        check_signature(exports[key, name], name, calls)
        if name == "capture_view" and (len(calls) != (2 if profile == "base" else 3) or len({c[4][0] for c in calls}) != len(calls)):
            raise ValueError("Camera did not affect rendered pixels")
        if key == "gfx" and name in ("prepare_quads", "prepare_spectrum"):
            if not all(c[3] == "false" for c in calls):
                raise ValueError(f"{key}.{name} changed an input during standalone fallback")
        elif profile != "edge" and name.startswith("prepare_") and name not in (
            "prepare_scopes", "prepare_stats", "prepare_history_push", "prepare_param_cache_store"
        ):
            if not any(c[3] == "true" for c in calls):
                raise ValueError(f"{key}.{name} left all test textures unchanged")
    return results


def digest(calls):
    h = hashlib.sha256()
    for kind, argc, value, changed, payload, _ in calls:
        for part in [f"{kind}/{argc}/{value}/{changed}/{len(payload)}".encode(), *payload]:
            h.update(struct.pack("<Q", len(part)))
            h.update(part)
    return h.hexdigest()


def compare(key, old, new, label):
    rows = []
    for name, (group, action) in sorted(routes()[key].items()):
        left, right = old[name], new[name]
        kind = left[0][0]
        count = sum(len(item) for row in left for item in row[4])
        same = [row[:5] for row in left] == [row[:5] for row in right]
        if not same:
            print(f"FAIL {label} {key}.{name} {len(left)} vs {len(right)}")
            for i, (a, b) in enumerate(zip(left, right)):
                if a[:5] != b[:5]:
                    print(f"  call {i+1} values {a[2][:80]} vs {b[2][:80]}, buffer match {a[4] == b[4]}")
                    break
        camera = name == "capture_view"
        gpu = camera or name.startswith("prepare_")
        def timings(items):
            return "/".join(t for row in items for t in re.findall(r"\bgpu_time_us=(\d+)", row[-1]))

        rows.append(dict(module=key, method=name, group=group, action=action, comparison=label,
                         pairs=len(left), check=kind, rejected=sum(r[0] == "expected-error" for r in left), bytes_compared=count,
                         gpu_frames=len(left) if gpu else 0,
                         different_from_input=sum(r[3] == "true" for r in left) if gpu and not camera else "",
                         old_gpu_us=timings(left), new_gpu_us=timings(right),
                         old_sha256=digest(left), new_sha256=digest(right), status="PASS" if same else "FAIL"))
    return rows


def binary_path(base, key, flat=False):
    stem = next(p.name for p in (ROOT / "NativeSrc").iterdir()
                if p.is_dir() and lua_api.OWNER.get(p.name, p.name.lower()) == key)
    file = stem + (".mod2" if key == "core" else ".aux2")
    if flat:
        return base / file
    return base / ("Script" if key == "core" else "Plugin/" + stem) / file


def verify_modules(work, args):
    dll = verify.find_luajit_dll(args.aviutl2_dir / "luaJIT.dll" if args.aviutl2_dir else None)
    if not dll:
        raise RuntimeError("AviUtl2 luaJIT.dll not found")
    dll = dll.resolve()
    compile_host(work)
    inventory = {"profile": args.profile, "lua": hashlib.sha256(lua_api.LIBRARY.read_bytes()).hexdigest(),
                 "luajit": hashlib.sha256(Path(dll).read_bytes()).hexdigest(), "modules": {}}
    variants = [("build" if args.bin else "staged", args.bin or ROOT, bool(args.bin))]
    if args.installed:
        if (args.installed / "Script/aul2box.lua").read_bytes() != lua_api.LIBRARY.read_bytes():
            raise ValueError("Installed Lua library differs from the one under test")
        variants.append(("installed", args.installed, False))
    rows = []
    for key in routes():
        first_new = None
        for label, root, flat in variants:
            binary = binary_path(root, key, flat).resolve(strict=True)
            inventory["modules"].setdefault(label, {})[key] = hashlib.sha256(binary.read_bytes()).hexdigest()
            pair = {}
            for mode in ("old", "new"):
                path = run(work, binary, key, label + "-" + mode, dll, args.profile)
                pair[mode] = records(path, key, args.profile)
                adapter = path / "adapter.txt"
                if adapter.exists():
                    renderer = adapter.read_text(encoding="utf-8")
                    if renderer != inventory.setdefault("renderer", renderer):
                        raise RuntimeError("D3D11 adapter changed during comparison")
            rows.extend(compare(key, pair["old"], pair["new"], label))
            if first_new is None:
                first_new = pair["new"]
            else:
                rows.extend(compare(key, pair["old"], first_new, "installed-old-to-" + variants[0][0] + "-new"))
            print(key, label, len(pair["old"]), "methods,", sum(map(len, pair["old"].values())), "pairs")
    return rows, inventory


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--profile", choices=("base", "variant", "edge"), default="base")
    cli.add_argument("--bin", type=Path, help="Flat build/bin folder, defaults to staged Script/ and Plugin/")
    cli.add_argument("--installed", type=Path, help="Additionally compare an installed data directory")
    cli.add_argument("--aviutl2-dir", type=Path)
    cli.add_argument("--work-root", type=Path, required=True, help="Existing scratch directory on a data drive")
    cli.add_argument("--report", type=Path, help="Write per-method CSV and adjacent JSON inventory")
    args = cli.parse_args()
    root = args.work_root.resolve(strict=True)
    if root.drive.upper() == os.environ.get("SystemDrive", "C:").upper():
        cli.error("Use a non-system drive for --work-root")
    lua_api.check()
    with tempfile.TemporaryDirectory(dir=root, prefix="aul2-native-") as work:
        rows, inventory = verify_modules(Path(work), args)
    if args.report:
        with args.report.open("w", encoding="utf-8-sig", newline="") as f:
            writer = csv.DictWriter(f, fieldnames=rows[0].keys())
            writer.writeheader()
            writer.writerows(rows)
        args.report.with_suffix(".json").write_text(json.dumps(inventory, indent=2, ensure_ascii=False) + "\n",
                                                    encoding="utf-8")
    failures = sum(row["status"] != "PASS" for row in rows)
    print(len(rows), "method comparisons,", failures, "failures")
    return int(failures > 0)


if __name__ == "__main__":
    raise SystemExit(main())
