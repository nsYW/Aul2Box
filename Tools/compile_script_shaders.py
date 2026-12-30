"""Build GfxCore's immutable shader library from the same sources used by Script2."""
import argparse
import concurrent.futures
import hashlib
import os
import shutil
from pathlib import Path
import re
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BLOCK = re.compile(r"--\[\[(pixel|compute)shader@(\w+):\s*(.*?)\]\]", re.S)
TRIANGLE = """
struct Output {float4 pos:SV_Position; float2 uv:TEXCOORD0;};
Output aul_fullscreen(uint id:SV_VertexID) {
    Output o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.pos = float4(2*o.uv.x-1,1-2*o.uv.y,0,1);
    return o;
}
"""


def catalog():
    shaders = {}
    for path in sorted((ROOT / "Script").rglob("*2")):
        if path.suffix not in {".anm2", ".cam2", ".obj2", ".scn2", ".tra2"}:
            continue
        for kind, name, code in BLOCK.findall(path.read_text(encoding="utf-8-sig")):
            value = (kind, code.strip())
            if shaders.setdefault(name, value) != value:
                raise ValueError(f"Conflicting shader name {name} in {path}")
    if not shaders:
        raise ValueError("No Script2 shaders found")
    return shaders


def compiler_id(fxc):
    # FXC loads its compiler DLL from the SDK or from Windows.
    exe = Path(shutil.which(str(fxc)) or fxc).resolve()
    digest = hashlib.sha256(exe.read_bytes())
    for folder in (exe.parent, Path(os.environ.get("SystemRoot", "C:/Windows")) / "System32"):
        dll = folder / "d3dcompiler_47.dll"
        if dll.is_file():
            digest.update(dll.read_bytes())
    return digest.digest()


def valid_dxbc(data):
    return (len(data) >= 32 and len(data) % 4 == 0 and data.startswith(b"DXBC")
            and struct.unpack_from("<I", data, 24)[0] == len(data))


def cached_compile(fxc, folder, cache, compiler, name, profile, source):
    flags = ["/nologo", "/O3", "/Qstrip_reflect", "/T", profile, "/E", name]
    # No include dependency tracker. Always compile location/time-sensitive text.
    if re.search(rb"#\s*include|__(?:FILE|DATE|TIME)__", source):
        cache = None
    if cache:
        key = hashlib.sha256(compiler + b"\0".join(f.encode() for f in flags) + b"\0" + source).digest()
        entry = cache / (name + ".bin")  # bounded to one version per entry point
        try:
            payload = entry.read_bytes()
            data = payload[64:]
            if (payload[:32] == key and valid_dxbc(data)
                    and hashlib.sha256(key + data).digest() == payload[32:64]):
                return data, True
        except OSError:
            pass
    path = folder / (name + ".hlsl")
    blob = path.with_suffix(".cso")
    path.write_bytes(source)
    subprocess.run([fxc, *flags, "/Fo", blob, path], check=True, stdout=subprocess.DEVNULL)
    data = blob.read_bytes()
    if not valid_dxbc(data):
        raise ValueError(name)
    if cache:
        try:
            tmp = path.with_suffix(".bin")
            tmp.write_bytes(key + hashlib.sha256(key + data).digest() + data)
            tmp.replace(entry)
        except OSError:
            pass  # read-only or concurrently replaced cache
    return data, False


def build(fxc, dest, use_cache=True):
    shaders = catalog()
    dest.parent.mkdir(parents=True, exist_ok=True)
    cache, compiler = None, None
    if use_cache:
        try:
            compiler = compiler_id(fxc)
            cache = dest.parent / "script_dxbc_cache"
            cache.mkdir(exist_ok=True)
        except OSError:
            cache = None
    with tempfile.TemporaryDirectory(dir=dest.parent) as folder:
        def compile_one(item):
            name, (kind, code) = item
            profile = {"pixel": "ps_5_0", "compute": "cs_5_0", "vertex": "vs_5_0"}[kind]
            data, hit = cached_compile(fxc, Path(folder), cache, compiler, name, profile,
                                       code.encode("ascii", errors="replace"))
            return name, kind, data, hit

        vs = ("aul_fullscreen", ("vertex", TRIANGLE))
        with concurrent.futures.ThreadPoolExecutor(6) as pool:
            compiled = list(pool.map(compile_one, [vs, *sorted(shaders.items())]))
    out = ["// Generated from Script2 at build time. Do not edit."]
    for i, (_, _, data, _) in enumerate(compiled):
        out.append(f"static constexpr uint32_t bytecode_{i}[] = {{")
        for start in range(0, len(data), 96):
            words = struct.iter_unpack("<I", data[start:start+96])
            out.append("".join(f"0x{w:x}," for w, in words))
        out.append("};")
    out.append("static constexpr BuiltinShader shaders[] = {")
    for i, (name, kind, _, _) in enumerate(compiled[1:], 1):
        cs = "true" if kind == "compute" else "false"
        out.append(f'{{"{name}",bytecode_{i},sizeof(bytecode_{i}),{cs}}},')
    out.append("};\n")
    payload = "\n".join(out).encode()
    if not dest.exists() or dest.read_bytes() != payload:
        dest.write_bytes(payload)
    hits = sum(row[3] for row in compiled)
    print(f"GfxCore embedded {len(shaders)} shaders, DXBC hits {hits}/{len(compiled)} including VS")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--fxc", default="fxc.exe")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--no-cache", action="store_true")
    args = parser.parse_args()
    build(args.fxc, args.out, not args.no_cache)
