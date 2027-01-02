#!/usr/bin/env python3
"""
package_au2pkg.py — Self-Contained Aul2Box 2-Package Release Builder & Validator
================================================================================
Builds the 2 clean release archives by default:
  1. Aul2Box_<version>.au2pkg.zip          (Unified AviUtl2 drag-and-drop installer)
  2. Aul2Box_Examples_<version>.zip        (Standalone example projects, rigs & gallery)

Optional source-build tier:
  - --tier perfopt -> Aul2Box_PerfOpt_<version>.au2pkg.zip

Features:
  - Zero external Python dependencies (Python 3.10+ stdlib only).
  - Dynamic version (--version v1.0.0) and dynamic section / HLSL / DXBC counts.
  - Deterministic ZIP entry ordering and timestamps for reproducible releases.
  - Built-in strict AviUtl2 8-root, package.ini, package.txt, Script2/Plugin depth,
    base-language protection, zero-empty-file, and relative-link validation.
  - Standalone validation for Aul2Box_Examples_<version>.zip (zip integrity, 0 empty
    files, 0 stray QQ_*.png screenshots, 0 internal handoff docs).
  - Optional SHA256SUMS.txt generation (--sha256).

Usage:
  python Tools/package_au2pkg.py --version v1.0.0 --out-dir dist --sha256
  python Tools/package_au2pkg.py --tier main --version v1.0.0 --out-dir dist
  python Tools/package_au2pkg.py --tier examples --version v1.0.0 --out-dir dist
  python Tools/package_au2pkg.py --tier perfopt --version v1.0.0 --out-dir dist
  python Tools/package_au2pkg.py --validate-only dist/Aul2Box_v1.0.0.au2pkg.zip dist/Aul2Box_Examples_v1.0.0.zip
"""
from __future__ import annotations

import argparse
import configparser
import hashlib
import posixpath
import re
import shutil
import sys
import tempfile
import zipfile
from dataclasses import dataclass, field
from pathlib import Path

if sys.platform == "win32":
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

REPO_URL = "https://github.com/nsYW/Aul2Box"
SCRIPT2_EXTS = {".anm2", ".obj2", ".cam2", ".scn2", ".tra2"}
PLUGIN_EXTS = {".aux2", ".auf2", ".aui2", ".auo2"}
LANG_PREFIXES = ("Default", "English", "简体中文", "한국어")
ALLOWED_ROOT_DIRS = {
    "Plugin",
    "Script",
    "Language",
    "Alias",
    "Figure",
    "Transition",
    "Preset",
    "Default",
}
ALLOWED_ROOT_FILES = {"package.ini", "package.txt"}
EXPECTED_AUX2_PLUGINS = (
    "AudioKit",
    "ColorIO",
    "CompKit",
    "GfxCore",
    "Mesh3D",
    "ParticleFX",
    "PerfOpt",
    "QuickFX",
    "SmartFX",
    "TextVec",
)
EXPECTED_PLUGIN_SCRIPT_DIRS = (
    "[ColorIO]",
    "[CompKit]",
    "[GfxCore]",
    "[Mesh3D]",
    "[ParticleFX]",
    "[PerfOpt]",
    "[SmartFX]",
    "[TextVec]",
)
EXPECTED_AUL2_SUFFIXES = (
    "Aul2Box_Pack",
    "Aul2Box_Plugins",
    "GfxCore",
    "PerfOpt",
    "ExEdit_Plus",
)
EXPECTED_PRESET_COUNT = 255
EXPECTED_AUL2_LIB_MIN = 19
INTERNAL_DOC_EXCLUDES = frozenset({
    "gemini_handoff.md",
    "next_steps.md",
    "project_review.md",
    "native_review.md",
    "deep_validation.md",
    "host_validation.md",
    "repair_validation.md",
    "render_audit.md",
    "render_coverage.md",
    "script_compactness.md",
    "controls_review.csv",
    "effect_field_decisions.csv",
})
USER_DOC_ZH_CN_COMPANIONS = (
    "LEGACY_DEPENDENCIES.csv",
    "CLASSIC_ROUTES.csv",
    "AUTO_PADDING.csv",
    "Optical-Flares.png",
)
MD_LINK_RE = re.compile(r"(!?\[[^\]]*\]\()([^)\s]+)(\))")
STRAY_SCREENSHOT_RE = re.compile(r"^qq_.*\.png$", re.IGNORECASE)
FORBIDDEN_EXTS = {".pdb", ".obj", ".ilk", ".exp", ".lib", ".exe", ".tmp", ".bak", ".pyc"}
FORBIDDEN_NAMES = {"thumbs.db", ".ds_store", "desktop.ini"}
BASE_LANG_FILENAMES = {f"{p}.aul2" for p in LANG_PREFIXES}
SHADER_BLOCK_RE = re.compile(
    r"--\[(=*)\[(pixelshader|computeshader)@([A-Za-z0-9_]+):?\s*\r?\n(.*?)\]\1\]",
    re.DOTALL,
)
SAFE_ID_RE = re.compile(r"^[A-Za-z0-9._-]+$")
DETERMINISTIC_ZIP_TIME = (2026, 1, 1, 0, 0, 0)


@dataclass
class RepoStats:
    aux2_files: list[Path] = field(default_factory=list)
    dxbc_by_plugin: dict[str, int] = field(default_factory=dict)
    total_dxbc: int = 0
    has_core_mod2: bool = False
    script2_total: int = 0
    user_script_files: int = 0
    user_sections: int = 0
    pack_bundles: int = 0
    pack_sections: int = 0
    exedit_files: int = 0
    exedit_sections: int = 0
    companion_scripts: int = 0
    aul2_lib_count: int = 0
    shader_hub_count: int = 0
    total_embedded_hlsl: int = 0
    aul2_count: int = 0
    preset_count: int = 0


def normalize_version(raw: str) -> str:
    v = raw.strip()
    if not v:
        raise ValueError("Version must not be empty.")
    return v if v.startswith("v") else f"v{v}"


def count_sections_in_script(path: Path) -> tuple[int, int]:
    """Return (user_sections, hidden_sections) for a Script2 file."""
    txt = path.read_text(encoding="utf-8-sig", errors="replace")
    is_bundle = path.stem.startswith("@") or bool(re.search(r"(?m)^@(?!@)\S+", txt))
    if not is_bundle:
        if re.search(r"(?m)^--hidemenu\b", txt):
            return (0, 1)
        return (1, 0)

    user_cnt = 0
    hidden_cnt = 0
    blocks = re.split(r"(?m)^(?=@(?!@)\S+)", txt)
    for blk in blocks:
        if not blk.startswith("@"):
            continue
        if re.search(r"(?m)^--hidemenu\b", blk):
            hidden_cnt += 1
        else:
            user_cnt += 1
    return (user_cnt, hidden_cnt)


def collect_repo_stats(repo_root: Path) -> RepoStats:
    stats = RepoStats()
    plugin_dir = repo_root / "Plugin"
    script_dir = repo_root / "Script"
    lang_dir = repo_root / "Language"
    preset_dir = repo_root / "Preset" / "Aul2Box"

    if plugin_dir.is_dir():
        stats.aux2_files = sorted(plugin_dir.rglob("*.aux2"))
        for aux in stats.aux2_files:
            dxbc_cnt = aux.read_bytes().count(b"DXBC")
            stats.dxbc_by_plugin[aux.stem] = dxbc_cnt
            stats.total_dxbc += dxbc_cnt

    stats.has_core_mod2 = (script_dir / "aul2box_core.mod2").is_file()
    lib_dir = script_dir / "aul2_lib"
    if lib_dir.is_dir():
        stats.aul2_lib_count = len(list(lib_dir.glob("*.lua")))

    if script_dir.is_dir():
        s2_files = sorted(
            p for p in script_dir.rglob("*")
            if p.is_file() and p.suffix.lower() in SCRIPT2_EXTS
        )
        stats.script2_total = len(s2_files)
        for sf in s2_files:
            txt = sf.read_text(encoding="utf-8", errors="replace")
            hlsl_cnt = len(SHADER_BLOCK_RE.findall(txt))
            stats.total_embedded_hlsl += hlsl_cnt
            rel = sf.relative_to(script_dir)
            if rel.as_posix() == "@Aul2Box_Shader.anm2":
                stats.shader_hub_count = hlsl_cnt
                continue

            u_sec, hidden = count_sections_in_script(sf)
            stats.user_script_files += 1
            stats.user_sections += u_sec
            folder = rel.parts[0] if len(rel.parts) > 1 else ""
            if folder == "[Aul2Box_Pack]":
                stats.pack_bundles += 1
                stats.pack_sections += u_sec
            elif folder == "[ExEdit_Plus]":
                stats.exedit_files += 1
                stats.exedit_sections += hidden
            elif folder.startswith("[") and folder.endswith("]"):
                stats.companion_scripts += 1

    if lang_dir.is_dir():
        stats.aul2_count = len(list(lang_dir.glob("*.aul2")))
    if preset_dir.is_dir():
        stats.preset_count = len(list(preset_dir.glob("*.object")))

    return stats


def write_deterministic_zip(stage_dir: Path, out_zip: Path) -> int:
    out_zip.parent.mkdir(parents=True, exist_ok=True)
    files = sorted(
        (p for p in stage_dir.rglob("*") if p.is_file()),
        key=lambda p: p.relative_to(stage_dir).as_posix().lower(),
    )
    with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
        for fp in files:
            arcname = fp.relative_to(stage_dir).as_posix()
            zinfo = zipfile.ZipInfo(filename=arcname, date_time=DETERMINISTIC_ZIP_TIME)
            zinfo.compress_type = zipfile.ZIP_DEFLATED
            zinfo.external_attr = 0o100644 << 16
            zf.writestr(zinfo, fp.read_bytes())
    return len(files)


def validate_au2pkg(zip_path: Path) -> tuple[list[str], list[str], int]:
    """Validate an .au2pkg.zip archive against strict AviUtl2 8-root packaging rules."""
    errors: list[str] = []
    warnings: list[str] = []

    if not zip_path.is_file():
        return ([f"Archive not found: {zip_path}"], warnings, 0)

    if not zip_path.name.lower().endswith(".au2pkg.zip"):
        warnings.append(f"Filename does not end with '.au2pkg.zip': {zip_path.name}")

    try:
        zf = zipfile.ZipFile(zip_path, "r")
    except zipfile.BadZipFile as exc:
        return ([f"Invalid zip file: {exc}"], warnings, 0)

    with zf:
        bad_member = zf.testzip()
        if bad_member is not None:
            errors.append(f"Corrupt ZIP member (CRC mismatch): {bad_member}")

        infos = [zi for zi in zf.infolist() if not zi.filename.endswith("/")]
        names = [zi.filename for zi in infos]
        file_count = len(names)
        if file_count == 0:
            errors.append("Archive contains 0 files.")

        has_ini = False
        has_txt = False
        seen_lower: set[str] = set()

        for zi in infos:
            name = zi.filename
            if zi.file_size == 0:
                errors.append(f"Empty (0-byte) file packaged: {name}")
            if "\\" in name:
                errors.append(f"Backslash path separator in zip entry: {name}")
            if name.startswith("/") or re.match(r"^[A-Za-z]:", name):
                errors.append(f"Absolute path in zip entry: {name}")
            parts = name.split("/")
            if any(part in ("", ".", "..") for part in parts):
                errors.append(f"Unsafe path segment in zip entry: {name}")
                continue

            low = name.lower()
            if low in seen_lower:
                errors.append(f"Case-insensitive duplicate zip entry: {name}")
            seen_lower.add(low)

            leaf = parts[-1]
            leaf_low = leaf.lower()
            ext = Path(leaf).suffix.lower()
            if ext in FORBIDDEN_EXTS or leaf_low in FORBIDDEN_NAMES:
                errors.append(f"Forbidden build/OS artifact packaged: {name}")
            if leaf_low in INTERNAL_DOC_EXCLUDES:
                errors.append(f"Internal review/handoff doc must not be packaged: {name}")
            if STRAY_SCREENSHOT_RE.match(leaf):
                errors.append(f"Stray screenshot must not be packaged: {name}")
            if any(part.lower() == "examples" for part in parts):
                errors.append(f"Examples/ must not be packaged inside .au2pkg.zip: {name}")

            if len(parts) == 1:
                if leaf not in ALLOWED_ROOT_FILES:
                    errors.append(
                        f"Disallowed root-level file (only package.ini/package.txt allowed): {name}"
                    )
                if leaf == "package.ini":
                    has_ini = True
                elif leaf == "package.txt":
                    has_txt = True
            else:
                top = parts[0]
                if top not in ALLOWED_ROOT_DIRS:
                    errors.append(
                        f"Disallowed top-level root '{top}' (AviUtl2 allows only {sorted(ALLOWED_ROOT_DIRS)}): {name}"
                    )
                    continue

                if top == "Script" and ext in SCRIPT2_EXTS:
                    if len(parts) > 3:
                        errors.append(f"Script2 file exceeds AviUtl2 max 1-level subfolder rule: {name}")

                if top == "Plugin" and ext in PLUGIN_EXTS:
                    if len(parts) > 3:
                        errors.append(f"Plugin binary exceeds AviUtl2 max 1-level subfolder rule: {name}")

                if top == "Language":
                    if len(parts) != 2 or ext != ".aul2":
                        errors.append(f"Invalid Language entry (must be Language/<Lang>.<Pack>.aul2): {name}")
                    elif leaf in BASE_LANG_FILENAMES:
                        errors.append(f"Must NOT overwrite AviUtl2 base language file: {name}")
                    elif leaf.count(".") < 2:
                        warnings.append(f"Language file should use differential '<Lang>.<Pack>.aul2' naming: {name}")

        pkg_id = ""
        if not has_ini:
            errors.append("Missing required root metadata file: package.ini")
        else:
            raw_ini = zf.read("package.ini")
            if raw_ini.startswith(b"\xef\xbb\xbf"):
                errors.append("package.ini must be UTF-8 without BOM")
            try:
                ini_txt = raw_ini.decode("utf-8")
                cp = configparser.ConfigParser(interpolation=None)
                cp.read_string(ini_txt)
                if not cp.has_section("package"):
                    errors.append("package.ini missing [package] section")
                else:
                    sec = cp["package"]
                    pkg_id = sec.get("id", "").strip()
                    pkg_name = sec.get("name", "").strip()
                    pkg_info = sec.get("information", "").strip()
                    uninst = sec.get("uninstallSubFolderFile", "").strip()
                    if not pkg_id or not SAFE_ID_RE.match(pkg_id):
                        errors.append(f"package.ini invalid id='{pkg_id}'")
                    if not pkg_name:
                        errors.append("package.ini missing non-empty 'name'")
                    if not pkg_info:
                        errors.append("package.ini missing non-empty 'information'")
                    if uninst != "1":
                        warnings.append(f"package.ini uninstallSubFolderFile='{uninst}' (expected '1')")
            except Exception as exc:
                errors.append(f"package.ini parse/UTF-8 error: {exc}")

        if pkg_id == "Aul2Box":
            for pname in EXPECTED_AUX2_PLUGINS:
                expected_aux = f"plugin/{pname.lower()}/{pname.lower()}.aux2"
                if expected_aux not in seen_lower:
                    errors.append(f"{pkg_id} missing required native plugin: Plugin/{pname}/{pname}.aux2")
            for req_entry in (
                "plugin/perfopt/tools/perfopt_cli.py",
                "script/aul2box_core.mod2",
                "script/aul2box.lua",
                "script/aul2_sdk.lua",
                "script/@aul2box_shader.anm2",
            ):
                if req_entry not in seen_lower:
                    errors.append(f"{pkg_id} missing required file: {req_entry}")

            aul2_lib_files = [
                n for n in seen_lower if n.startswith("script/aul2_lib/") and n.endswith(".lua")
            ]
            if len(aul2_lib_files) < EXPECTED_AUL2_LIB_MIN:
                errors.append(
                    f"{pkg_id} expected at least {EXPECTED_AUL2_LIB_MIN} Script/aul2_lib/*.lua modules, found {len(aul2_lib_files)}"
                )

            for sdir in ("[Aul2Box_Pack]", "[ExEdit_Plus]", *EXPECTED_PLUGIN_SCRIPT_DIRS):
                pref = f"script/{sdir.lower()}/"
                if not any(n.startswith(pref) for n in seen_lower):
                    errors.append(f"{pkg_id} missing script folder: Script/{sdir}/")

            lang_files = [n for n in seen_lower if n.startswith("language/") and n.endswith(".aul2")]
            expected_lang_count = len(LANG_PREFIXES) * len(EXPECTED_AUL2_SUFFIXES)
            if len(lang_files) != expected_lang_count:
                errors.append(
                    f"{pkg_id} expected {expected_lang_count} Language/*.aul2 files, found {len(lang_files)}"
                )

            preset_files = [
                n for n in seen_lower if n.startswith("preset/aul2box/") and n.endswith(".object")
            ]
            if len(preset_files) < EXPECTED_PRESET_COUNT:
                errors.append(
                    f"{pkg_id} expected at least {EXPECTED_PRESET_COUNT} Preset/Aul2Box/*.object files, found {len(preset_files)}"
                )

            packaged_readmes = [
                n for n in names if n.startswith("Plugin/GfxCore/README") and n.endswith(".md")
            ]
            for req_rm in ("README.md", "README.zh-CN.md", "README.ja.md", "README.ko.md"):
                if f"Plugin/GfxCore/{req_rm}" not in names:
                    errors.append(f"{pkg_id} missing README at Plugin/GfxCore/{req_rm}")
            for rname in packaged_readmes:
                base_dir = posixpath.dirname(rname)
                rtxt = zf.read(rname).decode("utf-8", errors="replace")
                for m in MD_LINK_RE.finditer(rtxt):
                    raw_target = m.group(2).strip()
                    if (
                        not raw_target
                        or raw_target.startswith("#")
                        or re.match(r"^[a-zA-Z][a-zA-Z0-9+.-]*:", raw_target)
                    ):
                        continue
                    rel_part = raw_target.split("#", 1)[0].split("?", 1)[0]
                    if not rel_part:
                        continue
                    resolved = posixpath.normpath(posixpath.join(base_dir, rel_part))
                    if resolved.lower() not in seen_lower:
                        errors.append(f"Broken relative link in {rname}: '{raw_target}' -> '{resolved}'")

        if not has_txt:
            errors.append("Missing root description file: package.txt")
        else:
            raw_txt = zf.read("package.txt")
            if raw_txt.startswith(b"\xef\xbb\xbf"):
                errors.append("package.txt must be UTF-8 without BOM")
            try:
                txt_str = raw_txt.decode("utf-8").strip()
                if not txt_str:
                    errors.append("package.txt is empty")
            except UnicodeDecodeError as exc:
                errors.append(f"package.txt UTF-8 decode error: {exc}")

    return (errors, warnings, file_count)


def validate_examples_zip(zip_path: Path) -> tuple[list[str], list[str], int]:
    """Validate the standalone Aul2Box_Examples_<version>.zip companion archive."""
    errors: list[str] = []
    warnings: list[str] = []

    if not zip_path.is_file():
        return ([f"Archive not found: {zip_path}"], warnings, 0)

    low_name = zip_path.name.lower()
    if low_name.endswith(".au2pkg.zip"):
        errors.append(f"Examples archive must be a regular .zip, not .au2pkg.zip: {zip_path.name}")
    elif not low_name.endswith(".zip"):
        warnings.append(f"Filename does not end with '.zip': {zip_path.name}")

    try:
        zf = zipfile.ZipFile(zip_path, "r")
    except zipfile.BadZipFile as exc:
        return ([f"Invalid zip file: {exc}"], warnings, 0)

    with zf:
        bad_member = zf.testzip()
        if bad_member is not None:
            errors.append(f"Corrupt ZIP member (CRC mismatch): {bad_member}")

        infos = [zi for zi in zf.infolist() if not zi.filename.endswith("/")]
        names = [zi.filename for zi in infos]
        file_count = len(names)
        if file_count == 0:
            errors.append("Examples archive contains 0 files.")

        seen_lower: set[str] = set()
        for zi in infos:
            name = zi.filename
            if zi.file_size == 0:
                errors.append(f"Empty (0-byte) file packaged: {name}")
            if "\\" in name:
                errors.append(f"Backslash path separator in zip entry: {name}")
            if name.startswith("/") or re.match(r"^[A-Za-z]:", name):
                errors.append(f"Absolute path in zip entry: {name}")
            parts = name.split("/")
            if any(part in ("", ".", "..") for part in parts):
                errors.append(f"Unsafe path segment in zip entry: {name}")
                continue

            low = name.lower()
            if low in seen_lower:
                errors.append(f"Case-insensitive duplicate zip entry: {name}")
            seen_lower.add(low)

            leaf = parts[-1]
            leaf_low = leaf.lower()
            ext = Path(leaf).suffix.lower()
            if len(parts) == 1 and leaf_low in ("package.ini", "package.txt"):
                errors.append(f"Examples archive must NOT include .au2pkg metadata: {name}")
            if ext in FORBIDDEN_EXTS or leaf_low in FORBIDDEN_NAMES:
                errors.append(f"Forbidden build/OS artifact packaged: {name}")
            if leaf_low in INTERNAL_DOC_EXCLUDES:
                errors.append(f"Internal review/handoff doc must not be packaged: {name}")
            if STRAY_SCREENSHOT_RE.match(leaf):
                errors.append(f"Stray screenshot must not be packaged: {name}")

        for req in (
            "examples/gallery.html",
            "examples/readme.md",
            "examples/rigs/readme.md",
            "readme.md",
            "readme.zh-cn.md",
            "readme.ja.md",
            "readme.ko.md",
        ):
            if req not in seen_lower:
                errors.append(f"Examples archive missing required file: {req}")

        root_aup2 = [
            n for n in seen_lower
            if n.startswith("examples/") and n.count("/") == 1 and n.endswith(".aup2")
        ]
        rig_aup2 = [
            n for n in seen_lower
            if n.startswith("examples/rigs/") and n.count("/") == 2 and n.endswith(".aup2")
        ]
        if len(root_aup2) < 18:
            errors.append(f"Examples archive expected at least 18 Examples/*.aup2 files, found {len(root_aup2)}")
        if len(rig_aup2) < 7:
            errors.append(f"Examples archive expected at least 7 Examples/Rigs/*.aup2 files, found {len(rig_aup2)}")

    return (errors, warnings, file_count)


def _copy_required(src: Path, dst: Path) -> None:
    if not src.is_file():
        raise FileNotFoundError(f"Required package asset missing: {src}")
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)


def _require_all_native_binaries(plugin_dir: Path, script_dir: Path) -> list[Path]:
    missing: list[str] = []
    aux_paths: list[Path] = []
    for name in EXPECTED_AUX2_PLUGINS:
        p = plugin_dir / name / f"{name}.aux2"
        if not p.is_file():
            missing.append(f"Plugin/{name}/{name}.aux2")
        else:
            aux_paths.append(p)
    core_mod = script_dir / "aul2box_core.mod2"
    if not core_mod.is_file():
        missing.append("Script/aul2box_core.mod2")
    if missing:
        raise FileNotFoundError(
            "Missing required native binary(ies) for packaging: " + ", ".join(missing)
        )
    return aux_paths


def _stage_readme(src: Path, dst: Path, rewrite_examples: bool = True) -> None:
    """Stage README*.md at Plugin/GfxCore/ and redirect excluded/Examples links to GitHub."""
    if not src.is_file():
        raise FileNotFoundError(f"Required README missing: {src}")
    text = src.read_text(encoding="utf-8-sig")

    def _rewrite_link(match: re.Match[str]) -> str:
        prefix, target, suffix = match.group(1), match.group(2), match.group(3)
        if not target or target.startswith("#") or re.match(r"^[a-zA-Z][a-zA-Z0-9+.-]*:", target):
            return match.group(0)
        rel_path, *frag = target.split("#", 1)
        clean_rel = rel_path.replace("\\", "/").lstrip("./")
        leaf = posixpath.basename(clean_rel).lower()
        is_excluded_doc = leaf in INTERNAL_DOC_EXCLUDES
        is_examples_link = rewrite_examples and (
            clean_rel == "Examples" or clean_rel.startswith("Examples/")
        )
        if is_excluded_doc or is_examples_link:
            anchor = f"#{frag[0]}" if frag else ""
            return f"{prefix}{REPO_URL}/blob/main/{clean_rel}{anchor}{suffix}"
        return match.group(0)

    rewritten = MD_LINK_RE.sub(_rewrite_link, text).replace("\r\n", "\n")
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_text(rewritten, encoding="utf-8", newline="\n")


def _copy_langs(repo_root: Path, stage: Path, suffixes: tuple[str, ...]) -> None:
    lang_root = repo_root / "Language"
    dst_root = stage / "Language"
    dst_root.mkdir(parents=True, exist_ok=True)
    for pref in LANG_PREFIXES:
        for suf in suffixes:
            src = lang_root / f"{pref}.{suf}.aul2"
            _copy_required(src, dst_root / src.name)


def _copy_script_dir(repo_root: Path, stage: Path, subdir: str) -> None:
    src_dir = repo_root / "Script" / subdir
    if not src_dir.is_dir():
        raise FileNotFoundError(f"Required script folder missing: {src_dir}")
    dst_dir = stage / "Script" / subdir
    dst_dir.mkdir(parents=True, exist_ok=True)
    for f in sorted(src_dir.iterdir()):
        if f.is_file() and f.suffix.lower() not in FORBIDDEN_EXTS and f.name.lower() not in FORBIDDEN_NAMES:
            shutil.copy2(f, dst_dir / f.name)


def build_main(
    repo_root: Path,
    out_dir: Path,
    version: str,
    stats: RepoStats,
) -> tuple[Path, list[str], list[str], int]:
    """Build the unified Aul2Box_<version>.au2pkg.zip AviUtl2 installer."""
    plugin_dir = repo_root / "Plugin"
    script_dir = repo_root / "Script"
    docs_dir = repo_root / "Docs"
    perfopt_cli = repo_root / "Tools" / "perfopt_cli.py"

    pkg_id = "Aul2Box"
    out_zip = out_dir / f"Aul2Box_{version}.au2pkg.zip"

    with tempfile.TemporaryDirectory(prefix="Aul2Box_main_") as td:
        stage = Path(td)

        # 1. All 10 native .aux2 plugins + CLI tools
        aux_paths = _require_all_native_binaries(plugin_dir, script_dir)
        aux_count = len(aux_paths)
        for aux in aux_paths:
            rel = aux.relative_to(plugin_dir)
            _copy_required(aux, stage / "Plugin" / rel)
        _copy_required(perfopt_cli, stage / "Plugin" / "PerfOpt" / "Tools" / "perfopt_cli.py")
        for tool_name in ("inspect_links.py", "simplify_keyframes.py"):
            tool_src = repo_root / "Tools" / tool_name
            if tool_src.is_file():
                _copy_required(tool_src, stage / "Plugin" / "PerfOpt" / "Tools" / tool_name)

        # 2. All Script/ files cleanly (aul2box_core.mod2, *.lua, aul2_lib/*.lua,
        #    @Aul2Box_Shader.anm2, [Aul2Box_Pack], [ExEdit_Plus], and all plugin script dirs)
        for sp in sorted(script_dir.rglob("*")):
            if not sp.is_file():
                continue
            rel_s = sp.relative_to(script_dir)
            if "__pycache__" in rel_s.parts:
                continue
            if sp.suffix.lower() in FORBIDDEN_EXTS or sp.name.lower() in FORBIDDEN_NAMES:
                continue
            _copy_required(sp, stage / "Script" / rel_s)

        # 3. All 20 four-language .aul2 packs
        _copy_langs(repo_root, stage, EXPECTED_AUL2_SUFFIXES)

        # 4. All 255 QuickFX presets
        preset_src_dir = repo_root / "Preset" / "Aul2Box"
        presets = sorted(preset_src_dir.glob("*.object"))
        if not presets:
            raise FileNotFoundError(f"No QuickFX presets found in {preset_src_dir}")
        for preset in presets:
            _copy_required(preset, stage / "Preset" / "Aul2Box" / preset.name)

        # 5. Clean user manuals & companion assets (NO internal handoff docs, NO Examples/)
        gfx_root = stage / "Plugin" / "GfxCore"
        docs_dst = gfx_root / "Docs"
        for lang_code in ("en", "zh-CN", "ja", "ko"):
            src_ld = docs_dir / lang_code
            if src_ld.is_dir():
                dst_ld = docs_dst / lang_code
                dst_ld.mkdir(parents=True, exist_ok=True)
                for dp in sorted(src_ld.glob("*.md")):
                    if dp.name.lower() in INTERNAL_DOC_EXCLUDES:
                        continue
                    shutil.copy2(dp, dst_ld / dp.name)
        zh_src_dir = docs_dir / "zh-CN"
        zh_dst_dir = docs_dst / "zh-CN"
        for comp_name in USER_DOC_ZH_CN_COMPANIONS:
            _copy_required(zh_src_dir / comp_name, zh_dst_dir / comp_name)
        for image in sorted((docs_dir / "assets").glob("showcase_*.png")):
            _copy_required(image, docs_dst / "assets" / image.name)
        for rp in sorted(repo_root.glob("README*.md")):
            _stage_readme(rp, gfx_root / rp.name, rewrite_examples=True)
        for extra_doc in ("LICENSE", "THIRD_PARTY_LICENSES.md", "CHANGELOG.md"):
            ep = repo_root / extra_doc
            if ep.is_file():
                _copy_required(ep, gfx_root / ep.name)

        pkg_name = f"Aul2Box {version}"
        pkg_info = (
            f"Aul2Box {version} — Unified AviUtl2 Suite: {aux_count} x64 .aux2 plugins "
            f"({stats.total_dxbc} DXBC) + aul2box_core.mod2 + aul2box.lua ({stats.aul2_lib_count} aul2_lib modules) + "
            f"@Aul2Box_Shader.anm2 ({stats.shader_hub_count} HLSL) + {stats.user_script_files} user scripts "
            f"({stats.user_sections} items, {stats.total_embedded_hlsl} HLSL) + {stats.aul2_count} 4-lang .aul2 packs + "
            f"{len(presets)} QuickFX presets + CLI & manuals"
        )
        pkg_txt = (
            f"Aul2Box {version} — Unified AviUtl2 Installer Package\n"
            f"=====================================================\n"
            f"Repository: {REPO_URL}\n"
            f"All-in-one drag-and-drop AviUtl2 package (strict 8-root compliant):\n"
            f"1. All {aux_count} x64 .aux2 native plugins ({stats.total_dxbc} embedded DXBC) + Script/aul2box_core.mod2\n"
            f"2. Unified Script/aul2box.lua + {stats.aul2_lib_count} Script/aul2_lib/*.lua modules + "
            f"Script/aul2_sdk.lua + Script/@Aul2Box_Shader.anm2 ({stats.shader_hub_count} HLSL 5.0 shaders)\n"
            f"3. All {stats.user_script_files} user scripts ({stats.user_sections} selectable items): "
            f"{stats.pack_bundles} [Aul2Box_Pack] ({stats.pack_sections} @) + "
            f"{stats.exedit_files} [ExEdit_Plus] ({stats.exedit_sections} hidden) + "
            f"{stats.companion_scripts} plugin companion scripts ({stats.total_embedded_hlsl} embedded HLSL total)\n"
            f"4. All {stats.aul2_count} four-language .aul2 packs (Default / English / 简体中文 / 한국어)\n"
            f"5. All {len(presets)} QuickFX presets in Preset/Aul2Box/\n"
            f"6. Offline CLI at Plugin/PerfOpt/Tools/perfopt_cli.py and user manuals at Plugin/GfxCore/Docs/\n"
            f"Note: Editable example projects (.aup2) & Gallery.html are distributed separately in "
            f"Aul2Box_Examples_{version}.zip so they do not clutter your AviUtl2 data folder.\n"
        )

        (stage / "package.ini").write_text(
            f"[package]\n"
            f"id={pkg_id}\n"
            f"name={pkg_name}\n"
            f"information={pkg_info}\n"
            f"uninstallSubFolderFile=1\n",
            encoding="utf-8",
            newline="\n",
        )
        (stage / "package.txt").write_text(pkg_txt, encoding="utf-8", newline="\n")

        write_deterministic_zip(stage, out_zip)

    errors, warnings, file_count = validate_au2pkg(out_zip)
    return (out_zip, errors, warnings, file_count)


def build_examples(
    repo_root: Path,
    out_dir: Path,
    version: str,
) -> tuple[Path, list[str], list[str], int]:
    """Build the standalone Aul2Box_Examples_<version>.zip archive."""
    examples_dir = repo_root / "Examples"
    if not examples_dir.is_dir():
        raise FileNotFoundError(f"Required Examples directory missing: {examples_dir}")

    out_zip = out_dir / f"Aul2Box_Examples_{version}.zip"

    with tempfile.TemporaryDirectory(prefix="Aul2Box_examples_") as td:
        stage = Path(td)

        for ep in sorted(examples_dir.rglob("*")):
            if not ep.is_file():
                continue
            rel = ep.relative_to(examples_dir)
            if "__pycache__" in rel.parts:
                continue
            leaf_low = ep.name.lower()
            if ep.suffix.lower() in FORBIDDEN_EXTS or leaf_low in FORBIDDEN_NAMES:
                continue
            if leaf_low in INTERNAL_DOC_EXCLUDES:
                continue
            if STRAY_SCREENSHOT_RE.match(ep.name):
                continue
            _copy_required(ep, stage / "Examples" / rel)

        for rp in sorted(repo_root.glob("README*.md")):
            _copy_required(rp, stage / rp.name)

        write_deterministic_zip(stage, out_zip)

    errors, warnings, file_count = validate_examples_zip(out_zip)
    return (out_zip, errors, warnings, file_count)


def build_perfopt(
    repo_root: Path,
    out_dir: Path,
    version: str,
    stats: RepoStats,
) -> tuple[Path, list[str], list[str], int]:
    """Build optional standalone Aul2Box_PerfOpt_<version>.au2pkg.zip when requested via --tier perfopt."""
    plugin_dir = repo_root / "Plugin"
    script_dir = repo_root / "Script"
    perfopt_cli = repo_root / "Tools" / "perfopt_cli.py"
    perfopt_dxbc = stats.dxbc_by_plugin.get("PerfOpt", 0)

    pkg_id = "Aul2Box_PerfOpt"
    out_zip = out_dir / f"{pkg_id}_{version}.au2pkg.zip"

    with tempfile.TemporaryDirectory(prefix=f"{pkg_id}_") as td:
        stage = Path(td)
        _copy_script_dir(repo_root, stage, "aul2_lib")
        _copy_required(plugin_dir / "PerfOpt" / "PerfOpt.aux2", stage / "Plugin" / "PerfOpt" / "PerfOpt.aux2")
        _copy_required(perfopt_cli, stage / "Plugin" / "PerfOpt" / "Tools" / "perfopt_cli.py")
        _copy_required(script_dir / "aul2box.lua", stage / "Script" / "aul2box.lua")
        _copy_required(script_dir / "aul2_sdk.lua", stage / "Script" / "aul2_sdk.lua")
        _copy_script_dir(repo_root, stage, "[PerfOpt]")
        _copy_langs(repo_root, stage, ("PerfOpt",))

        pkg_name = f"Aul2Box PerfOpt {version}"
        pkg_info = (
            f"Aul2Box PerfOpt {version} — Zero-hook D3D11 fast-path GPU filters ({perfopt_dxbc} DXBC), "
            f"1.2KB GPU reduction stats, dockable live monitor, timeline auditor, unified aul2box.lua & perfopt_cli.py"
        )
        pkg_txt = (
            f"Aul2Box PerfOpt {version} — Zero-Hook AviUtl2 Optimizer & Profiler\n"
            f"===============================================================\n"
            f"Repository: {REPO_URL}\n"
            f"100% official aviutl2_sdk ABI, zero binary hooks, CFG + CETCOMPAT hardened:\n"
            f"- Plugin/PerfOpt/PerfOpt.aux2: Zero-copy DXBC fast-path GPU filters ({perfopt_dxbc} DXBC), "
            f"1.2KB GPU stats reduction, Dockable Live Performance Monitor, Timeline Auditor & VRAM Governor\n"
            f"- Plugin/PerfOpt/Tools/perfopt_cli.py: Offline Script2/HLSL/PE hardening auditor CLI\n"
            f"- Script/aul2box.lua + Script/aul2_sdk.lua + Script/[PerfOpt]/PerfOpt_ProfilerHUD.anm2\n"
            f"- Language/{{Default,English,简体中文,한국어}}.PerfOpt.aul2\n"
        )

        (stage / "package.ini").write_text(
            f"[package]\n"
            f"id={pkg_id}\n"
            f"name={pkg_name}\n"
            f"information={pkg_info}\n"
            f"uninstallSubFolderFile=1\n",
            encoding="utf-8",
            newline="\n",
        )
        (stage / "package.txt").write_text(pkg_txt, encoding="utf-8", newline="\n")

        write_deterministic_zip(stage, out_zip)

    errors, warnings, file_count = validate_au2pkg(out_zip)
    return (out_zip, errors, warnings, file_count)


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def _expand_tiers(raw_tiers: list[str]) -> list[str]:
    expanded: list[str] = []
    for item in raw_tiers:
        t = item.strip().lower()
        targets = ("main", "examples") if t == "all" else (t,)
        for target in targets:
            if target not in expanded:
                expanded.append(target)
    return expanded


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Build and validate Aul2Box 2-package releases (.au2pkg.zip installer + Examples .zip)."
    )
    parser.add_argument(
        "--repo",
        type=Path,
        default=Path(__file__).resolve().parent.parent,
        help="Path to Aul2Box repository root (default: auto-detected).",
    )
    parser.add_argument(
        "--out-dir",
        type=Path,
        default=None,
        help="Output directory for release archives (default: repo root).",
    )
    parser.add_argument(
        "--version",
        default="v1.0.0",
        help="Release version tag, e.g. v1.0.0 (default: v1.0.0).",
    )
    parser.add_argument(
        "--tier",
        "--tiers",
        dest="tiers",
        nargs="+",
        type=str.lower,
        choices=["all", "main", "examples", "perfopt"],
        default=["all"],
        help="Package tier(s) to build: all (default: main + examples), main, examples, or optional perfopt.",
    )
    parser.add_argument(
        "--sha256",
        action="store_true",
        help="Write SHA256SUMS.txt into --out-dir alongside built packages.",
    )
    parser.add_argument(
        "--sha256-out",
        type=Path,
        default=None,
        help="Explicit path for SHA256SUMS.txt (implies --sha256).",
    )
    parser.add_argument(
        "--validate-only",
        nargs="+",
        type=Path,
        default=None,
        help="Validate one or more existing .au2pkg.zip or Examples .zip archives without building.",
    )
    args = parser.parse_args(argv)

    if args.validate_only:
        all_ok = True
        for zp in args.validate_only:
            if zp.name.lower().endswith(".au2pkg.zip"):
                errs, warns, cnt = validate_au2pkg(zp)
            else:
                errs, warns, cnt = validate_examples_zip(zp)
            status = "PASS" if not errs else "FAIL"
            print(f"[{status}] {zp.name:38s} | files={cnt:3d} | errors={len(errs)} | warnings={len(warns)}")
            for e in errs:
                print(f"  [ERR]  {e}")
            for w in warns:
                print(f"  [WARN] {w}")
            if errs:
                all_ok = False
        return 0 if all_ok else 1

    repo_root = args.repo.resolve()
    out_dir = (args.out_dir or repo_root).resolve()
    version = normalize_version(args.version)
    stats = collect_repo_stats(repo_root)
    targets = _expand_tiers(args.tiers)

    print(
        f"[Aul2Box Package Builder] version={version} | .aux2={len(stats.aux2_files)} "
        f"({stats.total_dxbc} DXBC) | mod2={'OK' if stats.has_core_mod2 else 'MISSING'} | "
        f"scripts={stats.user_script_files} ({stats.user_sections} items, "
        f"{stats.total_embedded_hlsl} HLSL) | .aul2={stats.aul2_count} | presets={stats.preset_count}"
    )

    built_paths: list[Path] = []
    all_ok = True
    for target in targets:
        try:
            if target == "main":
                zp, errs, warns, cnt = build_main(repo_root, out_dir, version, stats)
            elif target == "examples":
                zp, errs, warns, cnt = build_examples(repo_root, out_dir, version)
            elif target == "perfopt":
                zp, errs, warns, cnt = build_perfopt(repo_root, out_dir, version, stats)
            else:
                raise ValueError(f"Unknown tier: {target}")
        except Exception as exc:
            print(f"[FAIL] tier={target} ({version}): {exc}", file=sys.stderr)
            all_ok = False
            continue

        built_paths.append(zp)
        size_b = zp.stat().st_size
        status = "PASS" if not errs and not warns else ("FAIL" if errs else "WARN")
        print(
            f"  [{status}] {zp.name:38s} {size_b:>10,d} B | files={cnt:3d} | "
            f"errors={len(errs)} | warnings={len(warns)}"
        )
        for e in errs:
            print(f"    [ERR]  {e}")
        for w in warns:
            print(f"    [WARN] {w}")
        if errs:
            all_ok = False

    if (args.sha256 or args.sha256_out) and built_paths and all_ok:
        sums_path = args.sha256_out or (out_dir / "SHA256SUMS.txt")
        lines = [f"{sha256_file(p)}  {p.name}" for p in built_paths]
        sums_path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
        print(f"  [SHA256] Wrote {len(lines)} checksums -> {sums_path}")

    return 0 if all_ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
