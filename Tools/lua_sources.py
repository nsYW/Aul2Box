"""Edit the single-file distribution as Lua modules, without runtime imports.

The deployable Script/ tree remains the source of record. Split to a fresh
workspace, edit there, then assemble. Identical Script2 functions share one
editable snippet. Different coercion/default rules are kept separate.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import tempfile

ROOT = Path(__file__).resolve().parents[1] / "Script"
PARTS = ("bootstrap scalar native vector pga color curves motion noise geometry "
         "solvers dispatch performance bus plugins harmony utf8 time polygon "
         "math2d bezier sdf pigment layout tiling native2d interfaces").split()
SECTION = re.compile(r"(?m)(?=^-- ={20,}\n-- \d+\. )")
CLAMP = re.compile(r"(?ms)^local function safe_clamp\([^\n]+\n.*?^end\b")
INCLUDE = re.compile(r"(?m)^-- @include (safe_clamp_\d+\.lua)$")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def save(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode("utf-8"))


def split(work):
    work.mkdir(parents=True, exist_ok=True)
    if any(work.iterdir()):
        raise ValueError(f"Choose an empty workspace: {work}")
    sources = {}
    snippets = {}

    def reference(match):
        name = snippets.setdefault(match[0], f"safe_clamp_{len(snippets)+1:02}.lua")
        return "-- @include " + name

    for path in sorted(ROOT.rglob("*")):
        if path.suffix not in {".lua", ".anm2", ".obj2", ".cam2", ".tra2"}:
            continue
        data = path.read_bytes()
        text = data.decode("utf-8")
        key = path.relative_to(ROOT).as_posix()
        if key == "aul2box.lua":
            parts = SECTION.split(text)
            if len(parts) != len(PARTS):
                raise ValueError("Update PARTS to match the numbered Lua sections")
            for idx, (name, body) in enumerate(zip(PARTS, parts)):
                save(work / "lib" / f"{idx:02}_{name}.lua", body)
        elif CLAMP.search(text):
            save(work / "bundles" / key, CLAMP.sub(reference, text))
        else:
            continue
        sources[key] = digest(data)
    for body, name in snippets.items():
        save(work / "shared" / name, body + "\n")
    save(work / "sources.json", json.dumps(sources, indent=2, ensure_ascii=False) + "\n")
    print(f"Split {len(PARTS)} Lua units and {len(snippets)} distinct clamp implementations")


def assemble(work, check):
    sources = json.loads((work / "sources.json").read_text(encoding="utf-8"))
    changes = {}
    def expand(match):
        return (work / "shared" / match[1]).read_text(encoding="utf-8").rstrip("\n")

    for key, original in sources.items():
        target = (ROOT / key).resolve()
        target.relative_to(ROOT.resolve())
        old = target.read_bytes()
        if key == "aul2box.lua":
            text = "".join((work / "lib" / f"{i:02}_{name}.lua").read_text(encoding="utf-8")
                           for i, name in enumerate(PARTS))
        else:
            text = INCLUDE.sub(expand, (work / "bundles" / key).read_text(encoding="utf-8"))
        data = text.encode("utf-8")
        if data != old:
            if check or digest(old) != original:
                raise ValueError(f"Source changed independently: {key}")
            changes[target] = data
            sources[key] = digest(data)
    for path, data in changes.items():
        path.write_bytes(data)
    if changes:
        save(work / "sources.json", json.dumps(sources, indent=2, ensure_ascii=False) + "\n")
    print(f"Verified {len(sources)} scripts, updated {len(changes)}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_mutually_exclusive_group(required=True)
    actions.add_argument("--split", type=Path)
    actions.add_argument("--assemble", type=Path)
    actions.add_argument("--check", action="store_true")
    args = parser.parse_args()
    if args.check:
        with tempfile.TemporaryDirectory() as temp:
            split(Path(temp))
            assemble(Path(temp), True)
    elif args.split:
        split(args.split)
    else:
        assemble(args.assemble, False)
