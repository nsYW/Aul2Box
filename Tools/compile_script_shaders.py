"""Build GfxCore's immutable shader library from the same sources used by Script2."""
import argparse
import concurrent.futures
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


def build(fxc, dest):
    shaders = catalog()
    dest.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as folder:
        def compile_one(item):
            name, (kind, code) = item
            source = Path(folder) / (name + ".hlsl")
            blob = source.with_suffix(".cso")
            source.write_bytes(code.encode("ascii", errors="replace"))
            profile = {"pixel": "ps_5_0", "compute": "cs_5_0", "vertex": "vs_5_0"}[kind]
            subprocess.run([fxc, "/nologo", "/O3", "/Qstrip_reflect", "/T", profile,
                            "/E", name, "/Fo", blob, source], check=True, stdout=subprocess.DEVNULL)
            data = blob.read_bytes()
            if len(data) % 4 or not data.startswith(b"DXBC"):
                raise ValueError(name)
            return name, kind, data

        vs = ("aul_fullscreen", ("vertex", TRIANGLE))
        with concurrent.futures.ThreadPoolExecutor(6) as pool:
            compiled = list(pool.map(compile_one, [vs, *sorted(shaders.items())]))
    out = ["// Generated from Script2 at build time. Do not edit."]
    for i, (_, _, data) in enumerate(compiled):
        out.append(f"static constexpr uint32_t bytecode_{i}[] = {{")
        for start in range(0, len(data), 96):
            words = struct.iter_unpack("<I", data[start:start+96])
            out.append("".join(f"0x{w:x}," for w, in words))
        out.append("};")
    out.append("static constexpr BuiltinShader shaders[] = {")
    for i, (name, kind, _) in enumerate(compiled[1:], 1):
        cs = "true" if kind == "compute" else "false"
        out.append(f'{{"{name}",bytecode_{i},sizeof(bytecode_{i}),{cs}}},')
    out.append("};\n")
    payload = "\n".join(out).encode()
    if not dest.exists() or dest.read_bytes() != payload:
        dest.write_bytes(payload)
    print(f"GfxCore embedded {len(shaders)} shaders")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--fxc", default="fxc.exe")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    build(args.fxc, args.out)
