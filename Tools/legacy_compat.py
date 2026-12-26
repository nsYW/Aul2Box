"""Compile legacy Lua sections in memory and write a dependency report.

Only syntax is checked. This utility does not execute scripts, emit plugins
or script files, or start the editor.
"""
from __future__ import annotations

import argparse
import csv
import re
from collections import Counter
from pathlib import Path

from verify_all import LuaJITVM

EXCLUDED = {
    "@録画.obj", "@音声読み上げ.anm", "@すごろく.anm", "@ラインバブル風ゲーム.obj",
    "GetFontList.obj", "GetFileList.obj", "@GHデバッグ用.anm"
}
TYPES = {".anm", ".obj", ".tra", ".scn", ".cam"}
SECTION = re.compile(r"(?m)^@([^\r\n]+)")
REQUIRE = re.compile(r"""\brequire\s*\(?\s*["']([^"']+)["']""")
# The original 32-bit modules and their transitive dependencies cannot be copied
# into a 64-bit process. Only use the legacy interpreter's own standard libraries.
STANDARD = {"math", "string", "table", "coroutine", "package"}


def decode(path: Path) -> str:
    data = path.read_bytes()
    try:
        return data.decode("utf-8-sig")
    except UnicodeDecodeError:
        return data.decode("cp932")


def compile_only(vm: LuaJITVM, text: str) -> str:
    raw = text.encode("utf-8")
    rc = vm.lib.luaL_loadbuffer(vm.L, raw, len(raw), b"legacy")
    if rc:
        return vm._pop_str(rc)
    vm.lib.lua_settop(vm.L, 0)
    return ""


def sections(path: Path, source: str):
    headers = list(SECTION.finditer(source))
    if not headers:
        yield path.stem, source
    for i, header in enumerate(headers):
        stop = headers[i+1].start() if i+1 < len(headers) else len(source)
        yield header.group(1).strip(), source[header.end():stop]


def dependencies(source: str) -> list[str]:
    # Conservative. Tag possible dependencies for manual review.
    code = re.sub(r"(?m)^\s*--[^\n]*", "", source)
    needs = set(REQUIRE.findall(code)) - STANDARD
    if re.search(r"\brequire\b", REQUIRE.sub("", code)):
        needs.add("runtime module")
    if re.search(r"\b(?:dofile|loadfile|loadstring|loadlib)\s*\(?|\b(?:io|os)\s*\.", code):
        needs.add("external resources")
    if re.search(r"\bobj\.(?:pixeloption|putpixel|getpixeldata|putpixeldata)\b", code):
        needs.add("pixel ABI")
    return sorted(needs)


def audit(root: Path, report: Path, host: Path) -> Counter:
    if not root.is_dir() or report.suffix.lower() != ".csv" or root.resolve() in report.resolve().parents:
        raise ValueError("Specify a source directory and a new .csv outside it")
    vm = LuaJITVM((host / "luaJIT.dll").resolve())
    counts = Counter()
    try:
        with report.open("x", encoding="utf-8-sig", newline="") as log:
            writer = csv.writer(log)
            writer.writerow(["original", "section", "compiled", "error", "file_dependencies"])
            for path in sorted(root.rglob("*")):
                if not path.is_file() or path.suffix.lower() not in TYPES or path.name in EXCLUDED:
                    continue
                text = decode(path)
                if path.suffix.lower() == ".obj" and re.search(r"(?m)^v\s+[-0-9.]", text):
                    continue
                rel = path.relative_to(root).as_posix()
                deps = ", ".join(dependencies(text))
                for name, code in sections(path, text):
                    error = compile_only(vm, code)
                    counts["failed" if error else "compiled"] += 1
                    writer.writerow([rel, name, int(not error), error, deps])
    finally:
        vm.close()
    return counts


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--host", type=Path, required=True)
    args = parser.parse_args()
    counts = audit(args.source, args.output, args.host)
    print(dict(counts))
    raise SystemExit(int(bool(counts["failed"])))
