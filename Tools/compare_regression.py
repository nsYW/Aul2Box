"""Compare saved example controls in LuaJIT and complete shader frames on the same driver."""
import argparse
import json
from pathlib import Path
import struct

from verify_all import EXPECTED_VISUAL_CASES, gate3_luajit_all_sections, gate4_headless_d3d11_visual


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path, help="Trusted checkout with Script and Examples")
    parser.add_argument("--out", type=Path, required=True, help="New output directory")
    parser.add_argument("--warp", action="store_true")
    parser.add_argument("--luajit", type=Path)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    traces = []
    for tag, root in (("before", args.baseline.resolve()), ("after", Path(__file__).resolve().parents[1])):
        check = gate3_luajit_all_sections(root, args.luajit, True)
        if not check["ok"]:
            print(check.get("errors", check))
            return 1
        trace = check["example_trace"]
        traces.append(trace)
        (out / f"{tag}.json").write_text(json.dumps(trace, ensure_ascii=False, indent=2), encoding="utf-8")
        gpu = gate4_headless_d3d11_visual(root, args.warp, out/tag)
        if not gpu["ok"]:
            print(gpu)
            return 1
    errors = 0
    for key in sorted(traces[0].keys() | traces[1].keys()):
        if traces[0].get(key) != traces[1].get(key):
            print(f"Command or transform changed in {key}")
            errors += 1
    print(f"LuaJIT keyframes={len(traces[0])} differences={errors}")
    pixels = 0
    for key in sorted(EXPECTED_VISUAL_CASES):
        before, after = [(out / tag / f"{key}.rgba16f").read_bytes() for tag in ("before", "after")]
        w, h = struct.unpack_from("<II", before)
        if before[:8] != after[:8] or len(before) != 8+w*h*8 or len(before) != len(after):
            raise ValueError(f"{key} frame dimensions or data size differ")
        pixels += w*h
        if before != after:
            errors += 1
            delta = [abs(x[0]-y[0]) for x, y in zip(struct.iter_unpack("<e", before[8:]),
                                                     struct.iter_unpack("<e", after[8:]))]
            print(f"{key} changed channels={sum(x>0 for x in delta)} max_abs={max(delta)}")
    print(f"RGBA16F frames={len(EXPECTED_VISUAL_CASES)} pixels={pixels} total mismatches={errors}")
    return int(errors != 0)


if __name__ == "__main__":
    raise SystemExit(main())
