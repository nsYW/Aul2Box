#!/usr/bin/env python3
"""Bidirectional 4-language localization table toolchain for Aul2Box.

Allows contributors to review and edit user-facing translations in a single
spreadsheet-friendly CSV (Docs/localization_table.csv) and deterministically
apply those edits back to all Language/*.aul2 files (Default, 简体中文, English,
한국어) without corrupting encoding, line endings, or untouched keys.

Usage:
    python Tools/sync_localization_table.py export          # Generate CSV from Language/*.aul2
    python Tools/sync_localization_table.py apply           # Sync CSV edits -> Language/*.aul2
    python Tools/sync_localization_table.py check           # Verify CSV and .aul2 are in sync
    python Tools/sync_localization_table.py export --all    # Include every parameter & tooltip key
"""

from __future__ import annotations

import argparse
import csv
import pathlib
import re
import sys
from collections import defaultdict

REPO_ROOT = pathlib.Path(__file__).resolve().parents[1]
LANG_DIR = REPO_ROOT / "Language"
SCRIPT_DIR = REPO_ROOT / "Script" / "[Aul2Box_Pack]"
DEFAULT_CSV = REPO_ROOT / "Docs" / "localization_table.csv"

LANGS = [
    ("Default", "Default_JA"),
    ("简体中文", "zh_CN"),
    ("English", "English"),
    ("한국어", "ko_KR"),
]
PACKS = ["Aul2Box_Pack", "Aul2Box_Plugins", "GfxCore", "PerfOpt"]
CSV_FIELDS = ["category", "pack", "section", "key", "Default_JA", "zh_CN", "English", "ko_KR", "source"]


def parse_aul2(path: pathlib.Path) -> dict[str, dict[str, str]]:
    secs: dict[str, dict[str, str]] = {}
    if not path.is_file():
        return secs
    cur: str | None = None
    for raw in path.read_text(encoding="utf-8").splitlines():
        s = raw.strip()
        if not s or s.startswith(";"):
            continue
        if s.startswith("[") and s.endswith("]"):
            cur = s[1:-1]
            secs.setdefault(cur, {})
        elif "=" in raw and cur is not None:
            k, v = raw.split("=", 1)
            secs[cur][k] = v
    return secs


def load_all_packs() -> dict[str, dict[str, dict[str, dict[str, str]]]]:
    """Return data[pack][lang_prefix][section][key] = value."""
    data: dict[str, dict[str, dict[str, dict[str, str]]]] = {}
    for pack in PACKS:
        data[pack] = {}
        for lang_pfx, _ in LANGS:
            data[pack][lang_pfx] = parse_aul2(LANG_DIR / f"{lang_pfx}.{pack}.aul2")
    return data


def discover_visible_scripts() -> list[tuple[str, str, str, str, str]]:
    """Return list of (kind_label, raw_label, section_key, internal_sec, filename)."""
    kind_map = {
        ".anm2": "1_Animation_Filter",
        ".obj2": "2_Custom_Object",
        ".cam2": "3_Camera",
        ".scn2": "4_Transition",
        ".tra2": "5_Trackbar_Easing",
    }
    found: list[tuple[str, str, str, str, str]] = []
    if not SCRIPT_DIR.is_dir():
        return found
    for p in sorted(SCRIPT_DIR.iterdir()):
        ext = p.suffix.lower()
        if ext not in kind_map:
            continue
        txt = p.read_text(encoding="utf-8")
        stem = p.stem[1:] if p.stem.startswith("@") else p.stem
        blocks = re.split(r"(?m)^@([^\r\n]+)$", txt)
        for i in range(1, len(blocks), 2):
            sec = blocks[i].strip()
            body = blocks[i + 1]
            if re.search(r"(?m)^--hidemenu\b", body):
                continue
            lm = re.search(r"(?m)^--label:(.+)$", body)
            lab = lm.group(1).strip() if lm else "(Uncategorized)"
            found.append((kind_map[ext], lab, f"{sec}@{stem}", sec, p.name))
    return found


def build_rows(include_all: bool = False) -> list[dict[str, str]]:
    data = load_all_packs()
    rows: list[dict[str, str]] = []
    seen: set[tuple[str, str, str]] = set()

    def add_row(category: str, pack: str, section: str, key: str, source: str) -> None:
        sig = (pack, section, key)
        if sig in seen:
            return
        seen.add(sig)
        row = {
            "category": category,
            "pack": pack,
            "section": section,
            "key": key,
            "source": source,
        }
        for lang_pfx, col in LANGS:
            val = data[pack][lang_pfx].get(section, {}).get(key, "")
            if not val and section == "Effect":
                # Fallback to per-section self-key if not in [Effect]
                val = data[pack][lang_pfx].get(key, {}).get(key, "")
            row[col] = val
        rows.append(row)

    # 1. Category folder labels ([Effect] keys containing '\')
    for pack in PACKS:
        keys = set()
        for lang_pfx, _ in LANGS:
            keys.update(k for k in data[pack][lang_pfx].get("Effect", {}) if "\\" in k)
        for k in sorted(keys):
            add_row("0_Category_Folder", pack, "Effect", k, "Menu Category")

    # 2. Visible Script2 entries (grouped by kind & category)
    zh_eff = data["Aul2Box_Pack"]["简体中文"].get("Effect", {})
    vis = discover_visible_scripts()
    vis.sort(key=lambda x: (x[0], zh_eff.get(x[1], x[1]), x[4], x[3]))
    for kind_lbl, raw_lab, sec_key, _sec, fname in vis:
        zh_lab = zh_eff.get(raw_lab, raw_lab)
        cat = f"{kind_lbl} / {zh_lab}"
        # Prefer [Effect] if present, otherwise [sec_key]
        if sec_key in data["Aul2Box_Pack"]["简体中文"].get("Effect", {}):
            add_row(cat, "Aul2Box_Pack", "Effect", sec_key, fname)
        else:
            add_row(cat, "Aul2Box_Pack", sec_key, sec_key, fname)

    # 3. Native plugin filters & panels ([Effect] without '\' and without '@', plus visible [*.aux2] entries)
    hidden_native = {
        "GfxCore Layer Output",
        "GfxCore HDR Radiance GI",
        "GfxCore HDR Cinematic Post",
        "ColorIO GPU Scopes",
        "ColorIO ACES & Log Grading",
        "CompKit Flow Retime & Datamosh",
        "CompKit IBK Pro Chroma Keyer",
        "CompKit Optical Flares",
        "CompKit Z-Defocus",
        "Mesh3D Scene Light",
        "Mesh3D Scene Material",
        "ParticleFX GPU 1M Particles",
        "ParticleFX GPU Layer Dissolve",
        "ParticleFX GPU 2D MLS-MPM",
        "SmartFX Joint Denoise",
    }
    for pack in ("Aul2Box_Plugins", "GfxCore", "PerfOpt"):
        keys = []
        for k in data[pack]["简体中文"].get("Effect", {}):
            if "\\" not in k and "@" not in k:
                keys.append(k)
        for k in keys:
            if k in hidden_native:
                continue
            add_row("6_Native_Plugin", pack, "Effect", k, f"{pack}.aul2")
        for sec, kv in data[pack]["简体中文"].items():
            if sec.endswith(".aux2"):
                for k in kv:
                    if "::Dispatch" in k or k in hidden_native or k.startswith("PerfOpt Fast"):
                        continue
                    add_row(f"6_Native_Plugin / {sec}", pack, sec, k, sec)

    # 4. Top-bar & context menus ([Menu])
    for pack in ("Aul2Box_Plugins", "GfxCore", "PerfOpt"):
        keys = list(data[pack]["简体中文"].get("Menu", {}).keys())
        for k in keys:
            add_row("7_TopBar_And_Menus", pack, "Menu", k, f"{pack}.aul2")

    # 5. Control Center UI & all 46 plugin settings ([Aul2Box_ControlCenter])
    cc_keys = list(data["Aul2Box_Plugins"]["简体中文"].get("Aul2Box_ControlCenter", {}).keys())
    for k in cc_keys:
        add_row("8_Control_Center", "Aul2Box_Plugins", "Aul2Box_ControlCenter", k, "ControlCenter")

    # Optional --all: include every remaining key in all packs
    if include_all:
        for pack in PACKS:
            for sec, kv in data[pack]["简体中文"].items():
                for k in kv:
                    add_row(f"9_Full_{pack}", pack, sec, k, f"{pack}.aul2")

    return rows


def export_csv(csv_path: pathlib.Path, include_all: bool) -> int:
    rows = build_rows(include_all=include_all)
    csv_path.parent.mkdir(parents=True, exist_ok=True)
    # UTF-8 with BOM + LF so Excel/WPS opens CJK cleanly while staying Unix-LF clean
    with csv_path.open("w", encoding="utf-8-sig", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=CSV_FIELDS, lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    print(f"Exported {len(rows)} rows -> {csv_path}")
    return 0


def apply_csv(csv_path: pathlib.Path, check_only: bool = False) -> int:
    if not csv_path.is_file():
        print(f"ERROR: CSV not found: {csv_path}", file=sys.stderr)
        return 2

    # updates[pack][lang_pfx][section][key] = new_value
    updates: dict[str, dict[str, dict[str, dict[str, str]]]] = defaultdict(
        lambda: defaultdict(lambda: defaultdict(dict))
    )
    mirror_candidates: list[tuple[str, str, str, str]] = []
    explicit_keys: set[tuple[str, str, str]] = set()
    warnings: list[str] = []

    with csv_path.open("r", encoding="utf-8-sig", newline="") as f:
        reader = csv.DictReader(f)
        for row_no, row in enumerate(reader, 2):
            pack = (row.get("pack") or "").strip()
            sec = (row.get("section") or "").strip()
            key = (row.get("key") or "").strip()
            if not pack or not sec or not key:
                continue
            if pack not in PACKS:
                warnings.append(f"Row {row_no}: unknown pack '{pack}'")
                continue
            explicit_keys.add((pack, sec, key))
            for lang_pfx, col in LANGS:
                val = (row.get(col) or "").replace("\r", "").replace("\n", " ").strip()
                if val == "":
                    continue
                if col == "zh_CN" and sec in ("Effect", "Aul2Box_ControlCenter") and ("(" in val or ")" in val):
                    warnings.append(f"Row {row_no} zh_CN has ASCII parentheses: {key}={val}")
                updates[pack][lang_pfx][sec][key] = val
                # Keep [sec_key] self-title synchronized when editing [Effect] script title in summary CSV
                if pack == "Aul2Box_Pack" and sec == "Effect" and "@" in key:
                    mirror_candidates.append((pack, lang_pfx, key, val))

    for pack, lang_pfx, key, val in mirror_candidates:
        if (pack, key, key) not in explicit_keys:
            updates[pack][lang_pfx][key][key] = val

    changed_files = 0
    changed_keys = 0
    diffs: list[str] = []

    for pack, lang_map in updates.items():
        for lang_pfx, sec_map in lang_map.items():
            aul2_path = LANG_DIR / f"{lang_pfx}.{pack}.aul2"
            if not aul2_path.is_file():
                continue
            lines = aul2_path.read_text(encoding="utf-8").splitlines()
            out_lines: list[str] = []
            cur_sec: str | None = None
            file_changes = 0
            applied_in_sec: dict[str, set[str]] = defaultdict(set)

            for ln in lines:
                s = ln.strip()
                if s.startswith("[") and s.endswith("]"):
                    # Before switching section, append any new keys targeted at previous section
                    if cur_sec and cur_sec in sec_map:
                        trail = []
                        while out_lines and out_lines[-1] == "":
                            trail.append(out_lines.pop())
                        for k, v in sec_map[cur_sec].items():
                            if k not in applied_in_sec[cur_sec] and not (pack == "Aul2Box_Pack" and cur_sec == k and "@" in k):
                                out_lines.append(f"{k}={v}")
                                file_changes += 1
                                diffs.append(f"{aul2_path.name} [{cur_sec}] + {k}={v}")
                        out_lines.extend(reversed(trail))
                    cur_sec = s[1:-1]
                    out_lines.append(ln)
                    continue

                if cur_sec and cur_sec in sec_map and "=" in ln and not s.startswith(";"):
                    k, old_v = ln.split("=", 1)
                    if k in sec_map[cur_sec]:
                        new_v = sec_map[cur_sec][k]
                        applied_in_sec[cur_sec].add(k)
                        if new_v != old_v:
                            out_lines.append(f"{k}={new_v}")
                            file_changes += 1
                            diffs.append(f"{aul2_path.name} [{cur_sec}] {k}: '{old_v}' -> '{new_v}'")
                            continue
                out_lines.append(ln)

            # Flush trailing section additions
            if cur_sec and cur_sec in sec_map:
                trail = []
                while out_lines and out_lines[-1] == "":
                    trail.append(out_lines.pop())
                for k, v in sec_map[cur_sec].items():
                    if k not in applied_in_sec[cur_sec] and not (pack == "Aul2Box_Pack" and cur_sec == k and "@" in k):
                        out_lines.append(f"{k}={v}")
                        file_changes += 1
                        diffs.append(f"{aul2_path.name} [{cur_sec}] + {k}={v}")
                out_lines.extend(reversed(trail))

            if file_changes:
                changed_files += 1
                changed_keys += file_changes
                if not check_only:
                    aul2_path.write_text("\n".join(out_lines) + "\n", encoding="utf-8", newline="\n")

    for w in warnings[:20]:
        print(f"  [WARN] {w}")
    if len(warnings) > 20:
        print(f"  [WARN] ... and {len(warnings) - 20} more warnings")

    if check_only:
        if changed_keys:
            print(f"OUT OF SYNC: {changed_keys} key(s) differ across {changed_files} .aul2 file(s):")
            for d in diffs[:30]:
                print(f"  {d}")
            return 1
        print(f"IN SYNC: {csv_path.name} matches all Language/*.aul2 files (warnings={len(warnings)})")
        return 0

    print(f"Applied {changed_keys} key update(s) across {changed_files} .aul2 file(s) (warnings={len(warnings)})")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Export, apply, or check Aul2Box 4-language localization CSV table.")
    ap.add_argument("command", choices=["export", "apply", "check"])
    ap.add_argument("--csv", type=pathlib.Path, default=DEFAULT_CSV, help="Path to localization CSV table")
    ap.add_argument("--all", action="store_true", help="Include every parameter and tooltip key on export")
    args = ap.parse_args()

    if args.command == "export":
        return export_csv(args.csv, include_all=args.all)
    if args.command == "apply":
        return apply_csv(args.csv, check_only=False)
    return apply_csv(args.csv, check_only=True)


if __name__ == "__main__":
    raise SystemExit(main())
