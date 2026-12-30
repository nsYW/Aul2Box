"""Find an existing Script2 port or prepare a new UTF-8 draft without running V1 code."""
import argparse
import csv
from pathlib import Path
import re

from legacy_compat import TYPES, SECTION, compile_only, decode, dependencies, sections
from verify_all import find_luajit_dll, LuaJITVM

ROUTES = Path(__file__).resolve().parents[1] / "Docs/zh-CN/CLASSIC_ROUTES.csv"
LANG = {"zh-CN": "简体中文", "ja": "Default", "en": "English", "ko": "한국어"}


def lookup(query, lang):
    needle = query.replace("\\", "/").casefold()
    with ROUTES.open(encoding="utf-8-sig", newline="") as stream:
        for row in csv.DictReader(stream):
            if needle not in (row["legacy_file"] + " " + row["legacy_section"]).casefold():
                continue
            title = row["legacy_file"] + " @" + row["legacy_section"]
            label = row[LANG[lang]] or row["reason"]
            yield f"{title}  [{row['relation']} {row['access']}]  {label}  {row['current_file']}"


def draft(path, vm, section=None):
    if path.suffix.lower() not in TYPES:
        raise ValueError("Expected .anm, .obj, .cam, .scn or .tra")
    source = decode(path).replace("\r\n", "\n").replace("\r", "\n")
    if re.search(r"(?m)^v\s+[-0-9.]", source) and path.suffix.lower() == ".obj":
        raise ValueError("Mesh data")
    first = SECTION.search(source)
    if first and source[:first.start()].strip():
        raise ValueError("Review shared preamble before splitting the bundle")
    bundle = []
    names = set()
    for title, body in sections(path, source):
        if section is not None and title != section:
            continue
        if not title or title in names:
            raise ValueError("Empty or duplicate section name")
        names.add(title)
        needs = dependencies(body)
        if needs:
            raise ValueError(f"{title} requires manual porting ({', '.join(needs)})")
        if re.search(r"(?m)^\s*--script:|(?:^|\W)(?:_G|ffi|jit|package)\b", body):
            raise ValueError(f"{title} requires a runtime review")
        error = compile_only(vm, body)
        if error:
            raise ValueError(error)
        # Script2 accepts the indexed track/check and dialog headers. Keep
        # identifiers and calls verbatim. Do not replace tokens in Lua strings.
        if first:
            bundle.append("@" + title + "\n")
        bundle.append("--script:luaJIT\n" + body.lstrip("\n").rstrip("\n") + "\n")
    if not bundle:
        raise ValueError("No matching section")
    return "".join(bundle)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subs = parser.add_subparsers(dest="command", required=True)
    find = subs.add_parser("find", help="Look up installed suite equivalents")
    find.add_argument("query")
    find.add_argument("--lang", choices=LANG, default="zh-CN")
    convert = subs.add_parser("convert", help="Create a new Script2 draft for manual review")
    convert.add_argument("source", type=Path)
    convert.add_argument("output", type=Path)
    convert.add_argument("--section")
    convert.add_argument("--luajit", type=Path)
    args = parser.parse_args()
    if args.command == "find":
        for match in lookup(args.query, args.lang):
            print(match)
        return
    dll = find_luajit_dll(args.luajit)
    if not dll:
        parser.error("Specify the host library with --luajit")
    if args.output.suffix.lower() != args.source.suffix.lower() + "2":
        parser.error("Use the matching Script2 extension")
    vm = LuaJITVM(dll)
    try:
        text = draft(args.source, vm, args.section)
        with args.output.open("x", encoding="utf8", newline="\n") as out:
            out.write(text)
    except (ValueError, OSError) as err:
        parser.error(str(err))
    finally:
        vm.close()
    print("Syntax checked. Review the draft and host API differences before installing.")


if __name__ == "__main__":
    main()
