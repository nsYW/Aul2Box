"""Diff the raw V1 originals, V1 working copy and V2 menu presets without executing Lua.

The optional UTF-8 CSV includes all original titles, exclusions, duplicate bodies,
hidden compatibility paths and localized directions. A match is not a pixel test.
"""
import argparse
import csv
import hashlib
import os
import re
import stat
from collections import Counter, defaultdict
from pathlib import Path

from audit_controls import Header
from check_legacy_workflows import REFERENCE_ONLY, ROUTES, SCRIPT
from legacy_compat import TYPES, decode, sections
from verify_all import split_bundle

LANGS = ("Default", "简体中文", "English", "한국어")
EXCLUSIONS = {
    ("[rikky]/@すごろく.anm", "すごろく"): "game",
    ("[rikky]/@すごろく.anm", "フィールド6マップ追加"): "game",
    ("[rikky]/@ラインバブル風ゲーム.obj", "ゲームプレイ"): "game",
    ("[rikky]/@ラインバブル風ゲーム.obj", "ステージ制作"): "game",
    ("[rikky]/@録画.obj", "録画"): "manual recording",
    ("[rikky]/@録画.obj", "再生"): "manual recording",
    ("[rikky]/@録画.obj", "録画クリア"): "manual recording",
    ("[rikky]/@音声読み上げ.anm", "softalk"): "external speech engine",
    ("[rikky]/@音声読み上げ.anm", "softalk_AquesTalk10"): "external speech engine",
    ("[白水]/GetFontList.obj", "GetFontList"): "font inventory",
    ("[白水]/GetFileList.obj", "GetFileList"): "file inventory",
    ("[金の髭]/@GHデバッグ用.anm", "dbg1"): "developer diagnostics",
    ("[金の髭]/@GHデバッグ用.anm", "dbg2"): "developer diagnostics",
}
COPY_ONLY = {("[さつき]/ANM_ssd/@加減速TRA.tra", "スプリング")}
HIDDEN_TITLES = {
    "@Aul2Box_Classic.anm2": {"旧画像処理", "減色パレット", "相対座標共有", "剥ぎコラ"},
    "@Aul2Box_Classic.obj2": {"色変換RGB", "旧図形", "カメラ材質情報"},
    "@Aul2Box_Ease.tra2": {"中点無視"},
    "@Aul2Box_Utility.anm2": {"可変動画", "中点無視設定"},
}

# Intentionally hidden thin compatibility entries that keep existing projects loading
# while pointing new users to a verified visible successor in the standard menu.
COMPAT_SUCCESSORS = {
    ("@Aul2Box_Text.anm2", "文字アニメーション"): ("[Aul2Box_Pack]/@Aul2Box_Text.anm2", "文字標準アニメ"),
    ("@Aul2Box_Text.anm2", "文字組版"): ("[Aul2Box_Pack]/@Aul2Box_Text.anm2", "文字標準アニメ"),
    ("@Aul2Box_Text.anm2", "文字統合"): ("[Aul2Box_Pack]/@Aul2Box_Text.anm2", "文字標準アニメ"),
    ("@Aul2Box_Text.anm2", "切抜枠文字"): ("[Aul2Box_Pack]/@Aul2Box_Text.anm2", "文字標準アニメ"),
    ("@Aul2Box_Text3D.obj2", "自在文字配置"): ("[Aul2Box_Pack]/@Aul2Box_Text.anm2", "文字標準アニメ"),
    ("@Aul2Box_Text3D.obj2", "パス文字"): ("[Aul2Box_Pack]/@Aul2Box_Text.anm2", "文字標準アニメ"),
    ("@Aul2Box_Layout3D.anm2", "ベジェ移動"): ("[Aul2Box_Pack]/@Aul2Box_Layout3D.anm2", "統一クローン配列"),
    ("@Aul2Box_Layout3D.anm2", "連番配列"): ("[Aul2Box_Pack]/@Aul2Box_Layout3D.anm2", "統一クローン配列"),
    ("@Aul2Box_Layout3D.anm2", "3D配列"): ("[Aul2Box_Pack]/@Aul2Box_Layout3D.anm2", "統一クローン配列"),
    ("@Aul2Box_Motion.anm2", "複製配列"): ("[Aul2Box_Pack]/@Aul2Box_Layout3D.anm2", "統一クローン配列"),
    ("@Aul2Box_Motion.anm2", "スライド切替"): ("[Aul2Box_Pack]/@Aul2Box_Transition.scn2", "複合トランジション"),
    ("@Aul2Box_Motion.anm2", "展開と立方"): ("[Aul2Box_Pack]/@Aul2Box_Motion.anm2", "カード折紙"),
    ("@Aul2Box_Motion.anm2", "Trackingライン適用"): ("[Aul2Box_Pack]/@Aul2Box_Spline.obj2", "パスと曲線"),
    ("@Aul2Box_Spline.obj2", "3Dリボン"): ("[Aul2Box_Pack]/@Aul2Box_Spline.obj2", "パスと曲線"),
    ("@Aul2Box_Spline.obj2", "ベジェ軌道"): ("[Aul2Box_Pack]/@Aul2Box_Spline.obj2", "ベジェ曲線エディタ"),
    ("@Aul2Box_Ease.tra2", "解析補間"): ("[Aul2Box_Pack]/@Aul2Box_Ease.tra2", "かんたん緩急"),
    ("@Aul2Box_Ease.tra2", "ベジェ速度"): ("[Aul2Box_Pack]/@Aul2Box_Ease.tra2", "かんたん緩急"),
    ("@Aul2Box_Ease.tra2", "物理バネ"): ("[Aul2Box_Pack]/@Aul2Box_Ease.tra2", "かんたん緩急"),
    ("@Aul2Box_PixelCloud.anm2", "3D点群"): ("[Aul2Box_Pack]/@Aul2Box_Particle.anm2", "粒子本体"),
    ("@Aul2Box_PixelCloud.anm2", "画素3D展開"): ("[Aul2Box_Pack]/@Aul2Box_Particle.anm2", "粒子化崩解"),
    ("@Aul2Box_PixelCloud.anm2", "点群変形"): ("[Aul2Box_Pack]/@Aul2Box_Particle.anm2", "粒子本体"),
    ("@Aul2Box_Sim.obj2", "連結と群衆"): ("[Aul2Box_Pack]/@Aul2Box_Particle.anm2", "粒子本体"),
    ("@Aul2Box_Sim.obj2", "流体と波紋"): ("[Aul2Box_Pack]/@Aul2Box_Lens.anm2", "光学波紋"),
    ("@Aul2Box_Light.anm2", "光学フレア"): ("[Aul2Box_Pack]/@Aul2Box_GFX.obj2", "レンズフレア光源"),
    ("@Aul2Box_Color.anm2", "階調カーブ"): ("[Aul2Box_Pack]/@Aul2Box_Color.anm2", "シネマ調色"),
    ("@Aul2Box_Lens.anm2", "画像モーフ"): ("[Aul2Box_Pack]/@Aul2Box_Lens.anm2", "パペット"),
    ("@Aul2Box_Lens.anm2", "ボーンIK"): ("[Aul2Box_Pack]/@Aul2Box_Lens.anm2", "パペット"),
    ("@Aul2Box_Utility.anm2", "画像入出力"): ("[Aul2Box_Pack]/@Aul2Box_LayerBus.anm2", "共有バッファ"),
    ("@Aul2Box_GFX.obj2", "造形図形"): ("[Aul2Box_Pack]/@Aul2Box_GFX.obj2", "動的図形"),
    ("@Aul2Box_GFX.obj2", "光学と質感"): ("[Aul2Box_Pack]/@Aul2Box_GFX.obj2", "魔法陣HUD"),
    ("@Aul2Box_GFX.obj2", "和柄模様"): ("[Aul2Box_Pack]/@Aul2Box_GFX.obj2", "動的図形"),
    ("@Aul2Box_GFX.obj2", "装飾枠線"): ("[Aul2Box_Pack]/@Aul2Box_GFX.obj2", "動的図形"),
    ("@Aul2Box_GFX.obj2", "テーブル罫線"): ("[Aul2Box_Pack]/@Aul2Box_GFX.obj2", "時計と図表"),
    ("@Aul2Box_GFX.obj2", "UI基本図形"): ("[Aul2Box_Pack]/@Aul2Box_GFX.obj2", "動的図形"),
    ("@Aul2Box_GFX.obj2", "編集画面UI"): ("[Aul2Box_Pack]/@Aul2Box_GFX.obj2", "時計と図表"),
    ("@Aul2Box_GFX.obj2", "計測補助"): ("[Aul2Box_Pack]/@Aul2Box_GFX.obj2", "時計と図表"),
    ("@Aul2Box_GFX.obj2", "色彩スコープ"): ("[Aul2Box_Pack]/@Aul2Box_Color.anm2", "シネマ調色"),
    ("@Aul2Box_GFX.obj2", "スプライト字"): ("[Aul2Box_Pack]/@Aul2Box_Text.anm2", "文字標準アニメ"),
}


def fingerprint(text):
    return hashlib.sha256(text.replace("\r", "").strip().encode("utf8")).hexdigest()


def originals(root, skip=()):
    found = {}
    counts = Counter()
    if not root.is_dir():
        raise ValueError(f"Missing legacy source {root}")

    def keep(path):
        info = path.lstat()
        return (not path.is_symlink()
                and not getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
                and path not in skip)

    def raise_error(error):
        raise error

    for folder, dirs, files in os.walk(root, onerror=raise_error):
        dirs[:] = [d for d in dirs if keep(Path(folder) / d)]
        for name in files:
            path = Path(folder) / name
            if path.suffix.lower() not in TYPES or not keep(path):
                continue
            text = decode(path)
            if path.suffix.lower() == ".obj" and re.search(r"(?m)^v\s+[-0-9.]", text):
                counts["mesh"] += 1
                continue
            counts["scripts"] += 1
            for title, body in sections(path, text):
                key = path.relative_to(root).as_posix(), title
                if key in found:
                    raise ValueError(f"Repeated V1 section {key!r}")
                found[key] = fingerprint(body)
    return found, counts


def languages():
    catalogs = {}
    for lang in LANGS:
        sections_by_name = {}
        for pack in ("Aul2Box_Pack", "ExEdit_Plus"):
            src = SCRIPT.parent / "Language" / f"{lang}.{pack}.aul2"
            current = {}
            for line in src.read_text(encoding="utf-8-sig").splitlines():
                if line.startswith("[") and line.endswith("]"):
                    current = sections_by_name.setdefault(line[1:-1], {})
                elif "=" in line and not line.startswith(";"):
                    key, value = line.split("=", 1)
                    current[key] = value
        catalogs[lang] = sections_by_name
    return catalogs


def preset(body, controls):
    header = Header(body)
    errors = []
    if header.invalid:
        errors.append(f"Invalid visibility rules {header.invalid}")
    labels = {}
    assigned = {}
    for item in controls.split(";") if controls else ():
        if not re.fullmatch(r"\w+=-?\d+(?:\.\d+)?", item):
            errors.append(f"Invalid numeric preset {item}")
            continue
        key, raw = item.split("=")
        if key in assigned:
            errors.append(f"Repeated parameter {key}")
            continue
        n = assigned[key] = float(raw)
        position = re.fullmatch(r"param([1-9][0-9]*)", key)
        if position:
            params = re.findall(r"(?m)^--param:(.*),[-.0-9]+$", body)
            if int(position[1]) > len(params):
                errors.append(f"Unknown movement parameter {key}")
                continue
            name, _, options = params[int(position[1]) - 1].partition("/select/")
            if options:
                values = {float(num): title for title, num in (o.rsplit("=", 1) for o in options.split("/"))}
                if n not in values:
                    errors.append(f"Unknown movement choice {item}")
                    continue
                labels[key] = (name, values[n], True)
            else:
                labels[key] = (name, raw, False)
            continue
        if key in header.domains and n not in header.domains[key]:
            errors.append(f"Unknown choice {item}")
            continue
        line = re.search(r"(?m)^--(select|check|track|color)@" + key + r":(.+)$", body)
        if not line:
            dialog = re.search(r"(?m)^--dialog:(?:[^;\n]*;)*([^,;]+)/chk," + key + r"=", body)
            if not dialog or n not in (0, 1):
                errors.append(f"Unknown parameter {key}")
                continue
            labels[key] = (dialog[1], raw, False)
            continue
        name, *fields = line[2].split(",")
        if line[1] == "track" and not float(fields[0]) <= n <= float(fields[1]):
            errors.append(f"Out of range {item}")
            continue
        if line[1] == "color":
            if not n.is_integer() or not 0 <= n <= 0xffffff:
                errors.append(f"Invalid RGB value {item}")
                continue
            labels[key] = (name, f"#{int(n):06X}", False)
        elif line[1] == "select":
            opts = {int(num): label for label, num in (x.rsplit("=", 1) for x in fields)}
            if n not in opts:
                errors.append(f"Unknown select option {item}")
                continue
            labels[key] = (name.rsplit("=", 1)[0], opts[n], True)
        else:
            labels[key] = (name, raw, False)
    state = {key: domain[0] for key, domain in header.domains.items()} | assigned
    for key in assigned:
        if not header.visible(key, state):
            errors.append(f"Preset hides {key}")
    if errors:
        raise ValueError("; ".join(errors))
    return labels


def describe(catalogs, title, path, labels):
    section = title + Path(path).stem
    directions = {}
    for lang, catalog in catalogs.items():
        tr = catalog[section]
        steps = [tr[section]]
        for name, value, translate in labels.values():
            steps.append(tr[name] + "=" + (tr[value] if translate else value))
        directions[lang] = " → ".join(steps)
    return directions


def audit(raw_root, copy_root, routes, output=None):
    raw, counts = originals(raw_root, (copy_root, SCRIPT.parent))
    copy, _ = originals(copy_root)
    print("originals", dict(counts), "entries", len(raw), "V1 copy", len(copy))
    with routes.open(encoding="utf-8-sig", newline="") as stream:
        rows = list(csv.DictReader(stream))
    by_key = defaultdict(list)
    by_id = {}
    modern = {}
    catalogs = languages()
    issues = []
    for row in rows:
        key = row["legacy_file"], row["legacy_section"]
        rid = int(row["id"])
        if by_id.setdefault(rid, key) != key:
            issues.append(f"Duplicate ID {rid}")
        by_key[key].append(row)
        path, title = target = row["current_file"], row["current_section"]
        if target in modern:
            continue
        if Path(path).is_absolute() or ".." in Path(path).parts:
            raise ValueError(path)
        src = SCRIPT / path
        if not src.is_file():
            issues.append(f"{rid} missing file {path}")
            continue
        for name, body in split_bundle(decode(src), src.stem):
            modern[path, name] = body
    duplicates = defaultdict(list)
    for key in sorted(copy):
        if key in by_key:
            duplicates[copy[key]].append(by_key[key][0]["id"])
    duplicate_count = sum(len(group) - 1 for group in duplicates.values())
    report = []
    relations, access = Counter(), Counter()
    for key in sorted(raw.keys() | copy.keys() | by_key.keys()):
        skip = EXCLUSIONS.get(key)
        if key not in raw and key not in COPY_ONLY:
            issues.append(f"Missing original {key}")
        if key not in copy:
            issues.append(f"Missing in V1 copy {key}")
        if not by_key[key] and not skip:
            issues.append(f"Unmapped {key}")
        if skip and by_key[key]:
            issues.append(f"Conflicting exclusion {key}")
        source = ("original-only" if key not in copy else "copy-only" if key not in raw else
                  "same" if raw[key] == copy[key] else "modified")
        base = dict(legacy_file=key[0], legacy_section=key[1], source=source)
        if not by_key[key]:
            report.append(base | {"access": "excluded" if skip else "missing", "reason": skip or ""})
            continue
        if key[0] in REFERENCE_ONLY:
            base["reason"] = f"{REFERENCE_ONLY[key[0]]} (third-party, excluded from porting). Alternative only."
        items = by_key[key]
        relation = items[0]["relation"]
        relations[relation] += 1
        if (len({(r["id"], r["relation"]) for r in items}) != 1
                or relation not in ("candidate", "partial", "sequence")
                or relation == "sequence" and len(items) < 2
                or relation == "candidate" and len(items) != 1):
            issues.append(f"Invalid grouping {key}")
        seen = set()
        group = duplicates.get(copy.get(key), [])
        for r in items:
            rid = r["id"]
            path, title = r["current_file"], r["current_section"]
            body = modern.get((path, title))
            if not body:
                issues.append(f"{rid} missing section {path}/{title}")
                continue
            ident = path, title, tuple(sorted(r["controls"].split(";")))
            if ident in seen:
                issues.append(f"{rid} redundant step {ident}")
            seen.add(ident)
            status = "public"
            if "--hidemenu" in body.splitlines():
                status = "host-compat" if path.startswith("[ExEdit_Plus]/") else "compat"
                bname = Path(path).name
                if status == "compat" and title not in HIDDEN_TITLES.get(bname, ()):
                    succ = COMPAT_SUCCESSORS.get((bname, title))
                    if not succ:
                        issues.append(f"{rid} hidden menu target {title}")
                    else:
                        if succ not in modern:
                            sp = SCRIPT / succ[0]
                            if sp.is_file():
                                for sn, sb in split_bundle(decode(sp), sp.stem):
                                    modern[succ[0], sn] = sb
                        sbody = modern.get(succ)
                        if not sbody or "--hidemenu" in sbody.splitlines():
                            issues.append(f"{rid} broken successor {succ} for {title}")
            access[status] += 1
            try:
                labels = preset(body, r["controls"])
                localized = describe(catalogs, title, path, labels)
            except (ValueError, KeyError) as err:
                issues.append(f"{rid} {title} {err}")
                localized = {}
            report.append(base | r | localized | dict(access=status,
                          same_body=" ".join(group) if len(group) > 1 else ""))
    print("relations", dict(relations), "rows", dict(access), "duplicate bodies", duplicate_count)
    print("original differences", Counter("modified" if raw[k] != copy[k] else "same"
                                          for k in raw.keys() & copy.keys()))
    if output:
        keys = ["id", "legacy_file", "legacy_section", "source", "same_body", "relation",
                "access", "reason", *LANGS, "current_file", "current_section", "controls"]
        with output.open("x", encoding="utf-8-sig", newline="") as dest:
            writer = csv.DictWriter(dest, fieldnames=keys, lineterminator="\n")
            writer.writeheader()
            writer.writerows(report)
    for error in issues[:30]:
        print(error)
    return len(issues)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--originals", type=Path, default=SCRIPT.parents[1])
    parser.add_argument("--copy", type=Path)
    parser.add_argument("--routes", type=Path, default=ROUTES)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    root = args.originals.resolve()
    count = audit(root, (args.copy or root / "_Aul2Box_AviUtl1").resolve(), args.routes, args.output)
    raise SystemExit(f"{count} mapping issues" if count else 0)
