"""Verify the built DXBC, the distributed header and the DLL agree."""
import argparse
from pathlib import Path
import re


def extract(header: Path) -> bytes:
    array = header.read_text(encoding="utf-8").split("[]", 1)[1]
    blob = bytes(map(int, re.findall(r"\d+", array)))
    if not blob.startswith(b"DXBC"):
        raise ValueError(f"{header} is not a shader bytecode array")
    return blob


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    root = Path(__file__).resolve().parents[1]
    build = parser.parse_args().build.resolve()
    binaries = {}
    checked = 0
    pattern = "NativeSrc/*/shaders/generated/*_dxbc.hpp"
    expected = {p.relative_to(root) for p in root.glob(pattern)}
    actual = {p.relative_to(build) for p in build.glob(pattern)}
    if not expected or actual != expected:
        raise ValueError(f"DXBC inventory mismatch: {actual ^ expected}")
    for rel in sorted(expected):
        name = rel.parts[1]
        if name not in binaries:
            binaries[name] = (build / "bin" / (name + ".aux2")).read_bytes()
        if rel.name == "mpm_2d_dxbc.hpp":  # umbrella of individually checked shaders
            if (build / rel).read_text().split() != (root / rel).read_text().split():
                raise ValueError(f"DXBC include list mismatch: {rel}")
            continue
        blob = extract(build / rel)
        if blob != extract(root / rel):
            raise ValueError(f"Refresh {rel} with -UpdateInTreeDxbc")
        if blob not in binaries[name]:
            raise ValueError(f"{name}.aux2 does not contain {rel.name}")
        checked += 1
    print(f"PASS {checked} compiled DXBC blobs in {len(binaries)} plugins")


if __name__ == "__main__":
    main()
