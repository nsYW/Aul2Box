#!/usr/bin/env python3
"""
au2_sync_check.py — AviUtl2 Weekly-Update API & ABI Sync Checker
================================================================
Parses an AviUtl2 installation's `aviutl2.txt`, `lua.txt`, built-in `script.*2`,
and the vendored or updated `aviutl2_sdk` (`aviutl2_plugin_sdk.txt` + `*.h`),
compares them against `Tools/au2_api_baseline.json`, and prints an instant
Markdown adoption report with P0/P1/P2 triage.

Checks performed:
  1. New dated changelog entries in `aviutl2.txt`, `lua.txt`, `aviutl2_plugin_sdk.txt`.
  2. Newly added Script2 directives (`--*`), `obj.*` Lua APIs, and `obj.getinfo`/`getoption` keys.
  3. Newly added C-ABI structs, enums, and struct fields across all 8 `aviutl2_sdk` headers.
  4. Built-in `script.{anm2,obj2,cam2,scn2,tra2}` effect-key collision check vs `Script/`.

Usage:
  python Tools/au2_sync_check.py --aviutl2-dir <path-to-AviUtl2>
  python Tools/au2_sync_check.py --aviutl2-dir <path-to-AviUtl2> --update-baseline
  python Tools/au2_sync_check.py --aviutl2-dir <path-to-AviUtl2> --markdown-out report.md
"""
from __future__ import annotations

import argparse
import json
import os
import re
import sys
from pathlib import Path
from typing import Any

if sys.platform == "win32":
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

SCRIPT2_EXTS = {".anm2", ".obj2", ".cam2", ".scn2", ".tra2"}
DATE_HEADER_RE = re.compile(r"^\s*\[(\d{4}/\d{1,2}/\d{1,2})\](?:\s+ver\s+([0-9A-Za-z._-]+))?\s*$")
VERSION_BANNER_RE = re.compile(r"AviUtl\s+ExEdit2\s+version\s+([0-9A-Za-z._-]+)")
DIRECTIVE_RE = re.compile(r"(?:--|\[\[)([a-z][a-z0-9_]*)(?:@|:|\b)")
OBJ_API_RE = re.compile(r"\bobj\.([a-zA-Z_][a-zA-Z0-9_]*)")
OBJ_STR_ARG_RE = re.compile(r'\bobj\.(getinfo|getoption|setoption|getpoint|getvalue)\(\s*"([a-zA-Z0-9_.-]+)"')
STRUCT_DECL_RE = re.compile(r"^\s*(struct|enum\s+class|enum)\s+([A-Za-z_][A-Za-z0-9_]*)\b")
FIELD_OR_FN_RE = re.compile(
    r"^\s*(?:static\s+constexpr\s+|const\s+|unsigned\s+|signed\s+|enum\s+|struct\s+)*"
    r"(?:[A-Za-z_][A-Za-z0-9_:<>,\s\*&]+?)\s+"
    r"(?:\(\s*\*\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)|([A-Za-z_][A-Za-z0-9_]*)\s*(?:\[[^\]]*\]|\s*(?:=|:|\(|;)))"
)
ENUM_ITEM_RE = re.compile(r"^\s*([A-Za-z_][A-Za-z0-9_]*)\s*(?:=|,|\s|$)")
P0_KEYWORDS = ("落ちる", "例外", "クラッシュ", "crash", "ABI", "破損", "メモリ", "アンインストール", "スレッド")


def read_text_auto(path: Path) -> str:
    raw = path.read_bytes()
    for enc in ("utf-8-sig", "utf-8", "cp932"):
        try:
            return raw.decode(enc)
        except UnicodeDecodeError:
            continue
    return raw.decode("utf-8", errors="replace")


def parse_changelog_entries(text: str) -> list[dict[str, Any]]:
    entries: list[dict[str, Any]] = []
    cur: dict[str, Any] | None = None
    for line in text.splitlines():
        m = DATE_HEADER_RE.match(line)
        if m:
            if cur is not None:
                entries.append(cur)
            cur = {
                "date": m.group(1),
                "version": m.group(2) or "",
                "lines": [],
            }
            continue
        if cur is not None:
            stripped = line.strip()
            if stripped:
                cur["lines"].append(stripped)
    if cur is not None:
        entries.append(cur)
    return entries


def parse_aviutl2_txt(path: Path) -> dict[str, Any]:
    txt = read_text_auto(path)
    m = VERSION_BANNER_RE.search(txt)
    version = m.group(1) if m else "unknown"
    entries = parse_changelog_entries(txt)
    keys = [f"{e['date']}|{e['version']}" for e in entries]
    return {
        "version": version,
        "latest_date": entries[-1]["date"] if entries else "",
        "changelog_keys": keys,
        "entries_by_key": {f"{e['date']}|{e['version']}": e["lines"] for e in entries},
    }


def parse_lua_txt(path: Path) -> dict[str, Any]:
    txt = read_text_auto(path)
    entries = parse_changelog_entries(txt)
    changelog_dates = sorted({e["date"] for e in entries})

    # Separate reference body from changelog tail for directive / obj.* extraction
    ref_body = txt.split("更新履歴")[0] if "更新履歴" in txt else txt

    directives: set[str] = set()
    for line in ref_body.splitlines():
        s = line.strip()
        for m in re.finditer(r"(?:'|\s|^)--([a-z][a-z0-9_]*)(?:@|:|'|\s|,|$)", s):
            token = m.group(1)
            if token not in ("xxx", "xxxx"):
                directives.add(f"--{token}")
        for m in re.finditer(r"--\[\[(pixelshader|computeshader)@", s):
            directives.add(f"--[[{m.group(1)}@")
    # Also scan changelog for newly introduced directives
    for e in entries:
        for ln in e["lines"]:
            for m in re.finditer(r"--([a-z][a-z0-9_]*)", ln):
                token = m.group(1)
                if token not in ("xxx", "xxxx"):
                    directives.add(f"--{token}")

    obj_apis = sorted(set(OBJ_API_RE.findall(txt)))
    obj_subkeys: dict[str, list[str]] = {}
    sub_sets: dict[str, set[str]] = {}
    for m in OBJ_STR_ARG_RE.finditer(txt):
        fn, key = m.group(1), m.group(2)
        sub_sets.setdefault(fn, set()).add(key)
    for fn in sorted(sub_sets):
        obj_subkeys[fn] = sorted(sub_sets[fn])

    return {
        "latest_date": entries[-1]["date"] if entries else "",
        "changelog_dates": changelog_dates,
        "entries_by_date": {e["date"]: e["lines"] for e in entries},
        "directives": sorted(directives),
        "obj_apis": obj_apis,
        "obj_subkeys": obj_subkeys,
    }


def parse_sdk_headers(sdk_dir: Path) -> dict[str, Any]:
    sdk_txt_path = sdk_dir / "aviutl2_plugin_sdk.txt"
    entries: list[dict[str, Any]] = []
    if sdk_txt_path.is_file():
        entries = parse_changelog_entries(read_text_auto(sdk_txt_path))
    changelog_dates = sorted({e["date"] for e in entries})

    headers_snapshot: dict[str, dict[str, list[str]]] = {}
    for hdr in sorted(sdk_dir.glob("*.h")):
        txt = read_text_auto(hdr)
        # Strip block and line comments for clean struct parsing
        no_blk = re.sub(r"/\*.*?\*/", "", txt, flags=re.DOTALL)
        lines = [re.sub(r"//.*$", "", ln) for ln in no_blk.splitlines()]

        types_map: dict[str, set[str]] = {}
        cur_type: str | None = None
        cur_kind = ""
        brace_depth = 0

        for raw_ln in lines:
            ln = raw_ln.strip()
            if not ln or ln.startswith("#"):
                continue

            if cur_type is None:
                md = STRUCT_DECL_RE.match(ln)
                if md and "{" in ln:
                    cur_kind = md.group(1)
                    cur_type = md.group(2)
                    types_map.setdefault(cur_type, set())
                    brace_depth = ln.count("{") - ln.count("}")
                    if brace_depth <= 0:
                        cur_type = None
                continue

            open_c = ln.count("{")
            close_c = ln.count("}")
            if brace_depth == 1 and not ln.startswith("}"):
                if cur_kind.startswith("enum"):
                    me = ENUM_ITEM_RE.match(ln)
                    if me and me.group(1) not in ("struct", "enum", "class"):
                        types_map[cur_type].add(me.group(1))
                else:
                    # Skip nested anonymous/named struct headers, constructors/destructors
                    if not ln.startswith((cur_type + "(", "~" + cur_type, "template", "public:", "private:")):
                        mf = FIELD_OR_FN_RE.match(ln)
                        if mf:
                            ident = mf.group(1) or mf.group(2)
                            if ident and ident not in ("struct", "union", "enum", "constexpr", "return"):
                                types_map[cur_type].add(ident)

            brace_depth += open_c - close_c
            if brace_depth <= 0:
                cur_type = None
                brace_depth = 0

        headers_snapshot[hdr.name] = {k: sorted(v) for k, v in sorted(types_map.items())}

    return {
        "latest_date": entries[-1]["date"] if entries else "",
        "changelog_dates": changelog_dates,
        "entries_by_date": {e["date"]: e["lines"] for e in entries},
        "headers": headers_snapshot,
    }


def extract_global_effect_keys(path: Path, is_builtin: bool = False) -> list[str]:
    """Return exact AviUtl2 global effect keys registered by a Script2 file.

    AviUtl2 global key rules:
      - Built-in `script.*2`: bare section name `Section`
      - `@Bundle.*2`: `Section@Bundle`
      - Single-effect `Name.*2`: `Name` (or `Section@Name` if multi-section)
    """
    txt = read_text_auto(path)
    stem = path.stem
    is_bundle = stem.startswith("@") or bool(re.search(r"(?m)^@(?!@)\S+", txt))
    if not is_bundle:
        return [stem]

    secs: list[str] = []
    for ln in txt.splitlines():
        if ln.startswith("@") and not ln.startswith("@@"):
            name = ln[1:].strip()
            if name:
                secs.append(name)
    if not secs:
        return [stem]
    if is_builtin:
        return secs
    file_stem = stem[1:] if stem.startswith("@") else stem
    return [f"{sec}@{file_stem}" for sec in secs]


def check_builtin_key_collisions(repo_root: Path, aviutl2_dir: Path | None) -> list[str]:
    seen: dict[tuple[str, str], str] = {}
    collisions: list[str] = []

    if aviutl2_dir and aviutl2_dir.is_dir():
        for ext in sorted(SCRIPT2_EXTS):
            p = aviutl2_dir / f"script{ext}"
            if not p.is_file():
                continue
            for key in extract_global_effect_keys(p, is_builtin=True):
                seen[(ext, key)] = f"built-in script{ext}"

    script_root = repo_root / "Script"
    if not script_root.is_dir():
        return collisions

    for sf in sorted(script_root.rglob("*")):
        if not sf.is_file():
            continue
        ext = sf.suffix.lower()
        if ext not in SCRIPT2_EXTS:
            continue
        rel = sf.relative_to(repo_root).as_posix()
        for key in extract_global_effect_keys(sf, is_builtin=False):
            pair = (ext, key)
            if pair in seen:
                collisions.append(f"{ext} '{key}' ({rel} vs {seen[pair]})")
            else:
                seen[pair] = rel
    return collisions


def build_snapshot_dict(
    au2_info: dict[str, Any] | None,
    lua_info: dict[str, Any] | None,
    sdk_info: dict[str, Any],
) -> dict[str, Any]:
    snap: dict[str, Any] = {
        "schema_version": 1,
        "aviutl2": {
            "version": au2_info["version"] if au2_info else "unknown",
            "latest_date": au2_info["latest_date"] if au2_info else "",
            "changelog_keys": au2_info["changelog_keys"] if au2_info else [],
        },
        "lua": {
            "latest_date": lua_info["latest_date"] if lua_info else "",
            "changelog_dates": lua_info["changelog_dates"] if lua_info else [],
            "directives": lua_info["directives"] if lua_info else [],
            "obj_apis": lua_info["obj_apis"] if lua_info else [],
            "obj_subkeys": lua_info["obj_subkeys"] if lua_info else {},
        },
        "sdk": {
            "latest_date": sdk_info["latest_date"],
            "changelog_dates": sdk_info["changelog_dates"],
            "headers": sdk_info["headers"],
        },
    }
    return snap


def classify_line_priority(line: str) -> str:
    if any(k in line for k in P0_KEYWORDS):
        return "P0"
    if "追加" in line or "変更" in line:
        return "P1"
    return "P2"


def generate_markdown_report(
    baseline: dict[str, Any],
    au2_info: dict[str, Any] | None,
    lua_info: dict[str, Any] | None,
    sdk_info: dict[str, Any],
    collisions: list[str],
) -> tuple[str, bool]:
    lines: list[str] = []
    has_drift = False

    base_ver = baseline.get("aviutl2", {}).get("version", "unknown")
    cur_ver = au2_info["version"] if au2_info else "(not scanned)"

    lines.append("# AviUtl2 Weekly-Update API & ABI Sync Report")
    lines.append("")
    lines.append(f"- **Adopted Baseline**: AviUtl2 `{base_ver}` (Lua `{baseline.get('lua', {}).get('latest_date', '')}` | SDK `{baseline.get('sdk', {}).get('latest_date', '')}`)")
    lines.append(f"- **Live Target**: AviUtl2 `{cur_ver}` (Lua `{lua_info['latest_date'] if lua_info else 'N/A'}` | SDK `{sdk_info['latest_date']}`)")
    lines.append("")

    # 1. Built-in Key Collision Check (P0)
    lines.append("## 1. Built-in Effect-Key Collision Check (P0)")
    if not au2_info:
        lines.append("- *(Skipped: `--aviutl2-dir` not provided or missing `aviutl2.txt`.)*")
    elif collisions:
        has_drift = True
        lines.append(f"- **COLLISION DETECTED ({len(collisions)})**:")
        for c in collisions:
            lines.append(f"  - `[P0]` {c}")
    else:
        lines.append("- **PASS**: 0 effect-key collisions against built-in `script.{anm2,obj2,cam2,scn2,tra2}`.")
    lines.append("")

    # 2. aviutl2.txt Changelog Diff
    lines.append("## 2. AviUtl2 Host Changelog (`aviutl2.txt`)")
    if au2_info:
        base_keys = set(baseline.get("aviutl2", {}).get("changelog_keys", []))
        new_keys = [k for k in au2_info["changelog_keys"] if k not in base_keys]
        if new_keys:
            has_drift = True
            lines.append(f"- Found **{len(new_keys)}** new host release entry/entries:")
            for k in new_keys:
                dt, ver = k.split("|", 1)
                lines.append(f"  - **[{dt}]** `ver {ver}`")
                for item in au2_info["entries_by_key"].get(k, []):
                    prio = classify_line_priority(item)
                    lines.append(f"    - `[{prio}]` {item}")
        else:
            lines.append(f"- Up to date with baseline (`ver {cur_ver}`, latest `[{au2_info['latest_date']}]`).")
    else:
        lines.append("- *(Skipped: `aviutl2.txt` not present.)*")
    lines.append("")

    # 3. lua.txt Directives & obj.* API Diff
    lines.append("## 3. Script2 Directives & `obj.*` Lua API (`lua.txt`)")
    if lua_info:
        b_lua = baseline.get("lua", {})
        new_dates = [d for d in lua_info["changelog_dates"] if d not in set(b_lua.get("changelog_dates", []))]
        new_dirs = sorted(set(lua_info["directives"]) - set(b_lua.get("directives", [])))
        new_objs = sorted(set(lua_info["obj_apis"]) - set(b_lua.get("obj_apis", [])))

        new_subkeys: list[str] = []
        b_subs = b_lua.get("obj_subkeys", {})
        for fn, keys in lua_info["obj_subkeys"].items():
            diff_k = sorted(set(keys) - set(b_subs.get(fn, [])))
            for dk in diff_k:
                new_subkeys.append(f'obj.{fn}("{dk}")')

        if new_dates or new_dirs or new_objs or new_subkeys:
            has_drift = True
            if new_dirs:
                lines.append(f"- **New Script2 Directives (`[P1]`)**: {', '.join(f'`{d}`' for d in new_dirs)}")
            if new_objs:
                lines.append(f"- **New `obj.*` Symbols (`[P1]`)**: {', '.join(f'`obj.{o}`' for o in new_objs)}")
            if new_subkeys:
                lines.append(f"- **New `obj.*` Option/Info Keys (`[P1]`)**: {', '.join(f'`{s}`' for s in new_subkeys)}")
            if new_dates:
                lines.append(f"- **New `lua.txt` Changelog Dates**: {', '.join(new_dates)}")
                for d in new_dates:
                    for item in lua_info["entries_by_date"].get(d, []):
                        lines.append(f"  - `[{classify_line_priority(item)}]` [{d}] {item}")
        else:
            lines.append(
                f"- Up to date with baseline ({len(lua_info['directives'])} directives, "
                f"{len(lua_info['obj_apis'])} `obj.*` symbols, latest `[{lua_info['latest_date']}]`)."
            )
    else:
        lines.append("- *(Skipped: `lua.txt` not present.)*")
    lines.append("")

    # 4. aviutl2_sdk C-ABI Header & Changelog Diff
    lines.append("## 4. Native C-ABI SDK (`aviutl2_plugin_sdk.txt` & `*.h`)")
    b_sdk = baseline.get("sdk", {})
    new_sdk_dates = [d for d in sdk_info["changelog_dates"] if d not in set(b_sdk.get("changelog_dates", []))]
    b_headers = b_sdk.get("headers", {})

    new_types: list[str] = []
    new_fields: list[str] = []
    removed_fields: list[str] = []

    for hname, htypes in sdk_info["headers"].items():
        bh = b_headers.get(hname, {})
        for tname, fields in htypes.items():
            if tname not in bh:
                new_types.append(f"`{hname}::{tname}` ({len(fields)} members)")
            else:
                added = sorted(set(fields) - set(bh[tname]))
                removed = sorted(set(bh[tname]) - set(fields))
                for f in added:
                    new_fields.append(f"`{hname}::{tname}.{f}`")
                for f in removed:
                    removed_fields.append(f"`{hname}::{tname}.{f}`")

    if new_sdk_dates or new_types or new_fields or removed_fields:
        has_drift = True
        if removed_fields:
            lines.append(f"- **Removed/Renamed C-ABI Fields (`[P0]` — VERIFY ABI COMPATIBILITY)**: {', '.join(removed_fields[:20])}")
        if new_types:
            lines.append(f"- **New C-ABI Structs/Enums (`[P1]`)**: {', '.join(new_types[:20])}")
        if new_fields:
            lines.append(f"- **New C-ABI Struct Fields/Methods (`[P1]`)**: {', '.join(new_fields[:30])}")
        if new_sdk_dates:
            lines.append(f"- **New SDK Changelog Entries**: {', '.join(new_sdk_dates)}")
            for d in new_sdk_dates:
                for item in sdk_info["entries_by_date"].get(d, []):
                    lines.append(f"  - `[{classify_line_priority(item)}]` [{d}] {item}")
    else:
        total_types = sum(len(v) for v in sdk_info["headers"].values())
        total_members = sum(len(m) for h in sdk_info["headers"].values() for m in h.values())
        lines.append(
            f"- Up to date with baseline ({len(sdk_info['headers'])} headers, "
            f"{total_types} structs/enums, {total_members} members, latest `[{sdk_info['latest_date']}]`)."
        )
    lines.append("")

    # 5. Summary Verdict
    verdict = "SYNCED (0 unadopted API changes, 0 key collisions)" if not has_drift else "DRIFT DETECTED (review P0/P1 items above)"
    lines.append(f"## Summary Verdict: **{verdict}**")
    return ("\n".join(lines) + "\n", has_drift)


def main(argv: list[str] | None = None) -> int:
    repo_default = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(
        description="Check AviUtl2 installation & SDK updates against Aul2Box's adopted API baseline."
    )
    parser.add_argument(
        "--repo",
        type=Path,
        default=repo_default,
        help="Path to Aul2Box repository root.",
    )
    parser.add_argument(
        "--aviutl2-dir",
        type=Path,
        default=Path(os.environ["AVIUTL2_DIR"]) if os.environ.get("AVIUTL2_DIR") else None,
        help="Path to AviUtl2 installation containing aviutl2.txt and lua.txt (or set AVIUTL2_DIR).",
    )
    parser.add_argument(
        "--sdk-dir",
        type=Path,
        default=None,
        help="Path to aviutl2_sdk headers (default: <repo>/ThirdParty/aviutl2_sdk).",
    )
    parser.add_argument(
        "--baseline",
        type=Path,
        default=None,
        help="Path to baseline snapshot JSON (default: <repo>/Tools/au2_api_baseline.json).",
    )
    parser.add_argument(
        "--update-baseline",
        action="store_true",
        help="Write/update the baseline snapshot JSON from current target inputs.",
    )
    parser.add_argument(
        "--markdown-out",
        type=Path,
        default=None,
        help="Optional file path to write the Markdown report.",
    )
    parser.add_argument(
        "--strict",
        action="store_true",
        help="Exit non-zero if any API drift or key collision is detected.",
    )
    args = parser.parse_args(argv)

    repo_root = args.repo.resolve()
    sdk_dir = (args.sdk_dir or (repo_root / "ThirdParty" / "aviutl2_sdk")).resolve()
    baseline_path = (args.baseline or (repo_root / "Tools" / "au2_api_baseline.json")).resolve()

    if not sdk_dir.is_dir():
        print(f"[ERR] SDK directory not found: {sdk_dir}", file=sys.stderr)
        return 1

    au2_info = None
    lua_info = None
    if args.aviutl2_dir:
        au2_dir = args.aviutl2_dir.resolve()
        au2_txt = au2_dir / "aviutl2.txt"
        lua_txt = au2_dir / "lua.txt"
        if au2_txt.is_file():
            au2_info = parse_aviutl2_txt(au2_txt)
        else:
            print(f"[WARN] aviutl2.txt not found in {au2_dir}", file=sys.stderr)
        if lua_txt.is_file():
            lua_info = parse_lua_txt(lua_txt)
        else:
            print(f"[WARN] lua.txt not found in {au2_dir}", file=sys.stderr)

    sdk_info = parse_sdk_headers(sdk_dir)
    collisions = check_builtin_key_collisions(repo_root, args.aviutl2_dir)

    if args.update_baseline:
        snap = build_snapshot_dict(au2_info, lua_info, sdk_info)
        baseline_path.parent.mkdir(parents=True, exist_ok=True)
        baseline_path.write_text(
            json.dumps(snap, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
            newline="\n",
        )
        print(f"[OK] Updated API baseline snapshot -> {baseline_path}")
        if collisions:
            print(f"[ERR] {len(collisions)} built-in effect-key collision(s) detected!", file=sys.stderr)
            for c in collisions:
                print(f"  - {c}", file=sys.stderr)
            return 1
        return 0

    if not baseline_path.is_file():
        print(
            f"[ERR] Baseline snapshot not found: {baseline_path}. "
            f"Run with --update-baseline to initialize.",
            file=sys.stderr,
        )
        return 1

    baseline = json.loads(baseline_path.read_text(encoding="utf-8"))
    report_md, has_drift = generate_markdown_report(baseline, au2_info, lua_info, sdk_info, collisions)
    print(report_md, end="")

    if args.markdown_out:
        args.markdown_out.parent.mkdir(parents=True, exist_ok=True)
        args.markdown_out.write_text(report_md, encoding="utf-8", newline="\n")

    if collisions:
        return 2
    if args.strict and has_drift:
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
