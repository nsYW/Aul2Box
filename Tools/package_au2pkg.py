#!/usr/bin/env python3
"""
package_au2pkg.py — Self-Contained Aul2Box 4-Tier .au2pkg.zip Builder & Validator
=================================================================================
Builds all 4 strict AviUtl2 8-root compliant drag-and-drop installer archives:
  1. Aul2Box_PerfOpt_<version>.au2pkg.zip
  2. Aul2Box_Core_<version>.au2pkg.zip
  3. Aul2Box_Studio_<version>.au2pkg.zip
  4. Aul2Box_Complete_<version>.au2pkg.zip

Features:
  - Zero external Python dependencies (Python 3.10+ stdlib only).
  - Dynamic version (--version v1.0.0) and dynamic section / HLSL / DXBC counts.
  - Deterministic ZIP entry ordering and timestamps for reproducible releases.
  - Built-in strict AviUtl2 8-root, package.ini, package.txt, Script2/Plugin depth,
    and base-language protection validation.
  - Optional SHA256SUMS.txt generation (--sha256).

Usage:
  python Tools/package_au2pkg.py --version v1.0.0 --out-dir dist --sha256
  python Tools/package_au2pkg.py --validate-only dist/Aul2Box_Complete_v1.0.0.au2pkg.zip
"""
from __future__ import annotations

import argparse
import configparser
import hashlib
import os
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
    shader_hub_count: int = 0
    total_embedded_hlsl: int = 0
    aul2_count: int = 0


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

    if plugin_dir.is_dir():
        stats.aux2_files = sorted(plugin_dir.rglob("*.aux2"))
        for aux in stats.aux2_files:
            dxbc_cnt = aux.read_bytes().count(b"DXBC")
            stats.dxbc_by_plugin[aux.stem] = dxbc_cnt
            stats.total_dxbc += dxbc_cnt

    stats.has_core_mod2 = (script_dir / "aul2box_core.mod2").is_file()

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
        names = [n for n in zf.namelist() if not n.endswith("/")]
        file_count = len(names)
        if file_count == 0:
            errors.append("Archive contains 0 files.")

        has_ini = False
        has_txt = False
        seen_lower: set[str] = set()

        for name in names:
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
                    # Script/<file>.anm2 (len 2) or Script/<Sub>/<file>.anm2 (len 3)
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


def _copy_required(src: Path, dst: Path) -> None:
    if not src.is_file():
        raise FileNotFoundError(f"Required package asset missing: {src}")
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)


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


def _copy_sdk_samples(repo_root: Path, stage: Path) -> int:
    src_dir = repo_root / "Examples" / "SDK_Samples"
    if not src_dir.is_dir():
        return 0
    dst_dir = stage / "Plugin" / "GfxCore" / "SDK_Samples"
    copied = 0
    for f in sorted(src_dir.iterdir()):
        if f.is_file() and f.suffix.lower() not in FORBIDDEN_EXTS and f.name.lower() not in FORBIDDEN_NAMES:
            dst_dir.mkdir(parents=True, exist_ok=True)
            shutil.copy2(f, dst_dir / f.name)
            copied += 1
    return copied


def build_tier(
    tier: str,
    repo_root: Path,
    out_dir: Path,
    version: str,
    stats: RepoStats,
) -> tuple[Path, list[str], list[str], int]:
    plugin_dir = repo_root / "Plugin"
    script_dir = repo_root / "Script"
    docs_dir = repo_root / "Docs"
    perfopt_cli = repo_root / "Tools" / "perfopt_cli.py"

    perfopt_dxbc = stats.dxbc_by_plugin.get("PerfOpt", 0)
    gfxcore_dxbc = stats.dxbc_by_plugin.get("GfxCore", 0)
    aux_count = len(stats.aux2_files)

    pkg_id = f"Aul2Box_{tier}"
    out_zip = out_dir / f"{pkg_id}_{version}.au2pkg.zip"

    with tempfile.TemporaryDirectory(prefix=f"{pkg_id}_") as td:
        stage = Path(td)
        # All four tiers use the on-demand modules of aul2box.lua.
        if tier != "Complete":
            _copy_script_dir(repo_root, stage, "aul2_lib")

        if tier == "PerfOpt":
            _copy_required(plugin_dir / "PerfOpt" / "PerfOpt.aux2", stage / "Plugin" / "PerfOpt" / "PerfOpt.aux2")
            _copy_required(perfopt_cli, stage / "Plugin" / "PerfOpt" / "Tools" / "perfopt_cli.py")
            _copy_required(script_dir / "aul2box.lua", stage / "Script" / "aul2box.lua")
            _copy_required(script_dir / "aul2_sdk.lua", stage / "Script" / "aul2_sdk.lua")
            _copy_script_dir(repo_root, stage, "[PerfOpt]")
            _copy_langs(repo_root, stage, ("PerfOpt",))

            pkg_name = f"Aul2Box PerfOpt {version} — Zero-Hook Performance Optimizer & Profiler"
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

        elif tier == "Core":
            _copy_required(plugin_dir / "GfxCore" / "GfxCore.aux2", stage / "Plugin" / "GfxCore" / "GfxCore.aux2")
            _copy_required(script_dir / "aul2box.lua", stage / "Script" / "aul2box.lua")
            _copy_required(script_dir / "aul2_sdk.lua", stage / "Script" / "aul2_sdk.lua")
            for eng_mod in ("aul2_path_cloner.lua", "aul2_mask_vector.lua", "aul2_warp_field.lua", "aul2_time_delay.lua"):
                _copy_required(script_dir / eng_mod, stage / "Script" / eng_mod)
            _copy_required(script_dir / "aul2box_core.mod2", stage / "Script" / "aul2box_core.mod2")
            _copy_required(script_dir / "@Aul2Box_Shader.anm2", stage / "Script" / "@Aul2Box_Shader.anm2")
            for sub in ("[Aul2Box_Pack]", "[ExEdit_Plus]", "[GfxCore]"):
                _copy_script_dir(repo_root, stage, sub)
            _copy_langs(repo_root, stage, ("GfxCore", "Aul2Box_Pack", "ExEdit_Plus"))

            pkg_name = (
                f"Aul2Box Core {version} — Unified Library, {stats.pack_bundles} Pack Suites "
                f"({stats.pack_sections} @) & legacy project support"
            )
            pkg_info = (
                f"Aul2Box Core {version} — aul2box.lua + aul2box_core.mod2 + @Aul2Box_Shader.anm2 "
                f"({stats.shader_hub_count} HLSL) + GfxCore.aux2 ({gfxcore_dxbc} DXBC) + "
                f"{stats.pack_bundles} [Aul2Box_Pack] ({stats.pack_sections} @) + "
                f"{stats.exedit_files} [ExEdit_Plus] ({stats.exedit_sections} hidden) + 4-lang .aul2"
            )
            pkg_txt = (
                f"Aul2Box Core {version} — Unified Script2 & Native Core Distribution\n"
                f"================================================================\n"
                f"Repository: {REPO_URL}\n"
                f"- Script/aul2box.lua + Script/aul2_sdk.lua + Script/aul2box_core.mod2 + Script/@Aul2Box_Shader.anm2 "
                f"({stats.shader_hub_count} HLSL 5.0 shaders)\n"
                f"- Plugin/GfxCore/GfxCore.aux2 ({gfxcore_dxbc} precompiled DXBC shaders, zero-copy HDR D3D11 engine)\n"
                f"- Script/[Aul2Box_Pack]/*: All {stats.pack_bundles} @Aul2Box_* unified suites "
                f"({stats.pack_sections} @ sub-scripts across all 5 AviUtl2 categories)\n"
                f"- Script/[ExEdit_Plus]/*: {stats.exedit_files} legacy ExEdit project bundles "
                f"({stats.exedit_sections} hidden scripts)\n"
                f"- Language/{{Default,English,简体中文,한국어}}.{{GfxCore,Aul2Box_Pack,ExEdit_Plus}}.aul2\n"
            )

        elif tier == "Studio":
            if aux_count == 0:
                raise FileNotFoundError(f"No compiled .aux2 plugins found under {plugin_dir}")
            for aux in stats.aux2_files:
                rel = aux.relative_to(plugin_dir)
                _copy_required(aux, stage / "Plugin" / rel)
            _copy_required(script_dir / "aul2box.lua", stage / "Script" / "aul2box.lua")
            _copy_required(script_dir / "aul2_sdk.lua", stage / "Script" / "aul2_sdk.lua")
            for eng_mod in ("aul2_path_cloner.lua", "aul2_mask_vector.lua", "aul2_warp_field.lua", "aul2_time_delay.lua"):
                _copy_required(script_dir / eng_mod, stage / "Script" / eng_mod)
            _copy_required(script_dir / "aul2box_core.mod2", stage / "Script" / "aul2box_core.mod2")
            _copy_required(script_dir / "@Aul2Box_Shader.anm2", stage / "Script" / "@Aul2Box_Shader.anm2")
            audio = Path("[Aul2Box_Pack]") / "@Aul2Box_Audio.anm2"
            _copy_required(script_dir / audio, stage / "Script" / audio)
            for sub in ("[GfxCore]", "[PerfOpt]", "[Mesh3D]", "[SmartFX]", "[ParticleFX]", "[CompKit]", "[ColorIO]", "[TextVec]"):
                _copy_script_dir(repo_root, stage, sub)
            sdk_sample_cnt = _copy_sdk_samples(repo_root, stage)
            _copy_langs(repo_root, stage, ("GfxCore", "PerfOpt", "Aul2Box_Plugins", "Aul2Box_Pack"))

            pkg_name = f"Aul2Box Studio {version} — All {aux_count} Native .aux2 Hubs & Core Engine"
            pkg_info = (
                f"Aul2Box Studio {version} — All {aux_count} CFG+CET hardened x64 .aux2 hubs "
                f"({stats.total_dxbc} DXBC) + aul2box_core.mod2 + aul2box.lua + aul2_sdk.lua + @Aul2Box_Shader.anm2 "
                f"({stats.shader_hub_count} HLSL) + {stats.companion_scripts} companion scripts + 4-lang .aul2"
            )
            pkg_txt = (
                f"Aul2Box Studio {version} — All {aux_count} Native Hardware D3D11/Audio/Vector .aux2 Hubs\n"
                f"============================================================================\n"
                f"Repository: {REPO_URL}\n"
                f"- All {aux_count} x64 .aux2 plugins ({stats.total_dxbc} embedded DXBC including Script2 cache shaders, "
                f"100% official SDK, 0 hooks):\n"
                f"  {', '.join(p.stem for p in stats.aux2_files)}\n"
                f"- Unified Core & Public SDK: Script/aul2box.lua, Script/aul2_sdk.lua, Script/aul2box_core.mod2, "
                f"Script/@Aul2Box_Shader.anm2 ({stats.shader_hub_count} HLSL 5.0 shaders)\n"
                f"- All {stats.companion_scripts} companion scripts: "
                f"[GfxCore], [PerfOpt], [Mesh3D], [SmartFX], [ParticleFX], [CompKit], [ColorIO], [TextVec]\n"
                f"- AudioKit panel: Script/[Aul2Box_Pack]/@Aul2Box_Audio.anm2\n"
                + (f"- Third-party SDK samples ({sdk_sample_cnt} files): Plugin/GfxCore/SDK_Samples/\n" if sdk_sample_cnt else "")
                + f"- Language/{{Default,English,简体中文,한국어}}.{{GfxCore,PerfOpt,Aul2Box_Plugins,Aul2Box_Pack}}.aul2\n"
            )

        elif tier == "Complete":
            if aux_count == 0:
                raise FileNotFoundError(f"No compiled .aux2 plugins found under {plugin_dir}")
            for aux in stats.aux2_files:
                rel = aux.relative_to(plugin_dir)
                _copy_required(aux, stage / "Plugin" / rel)
            _copy_required(perfopt_cli, stage / "Plugin" / "PerfOpt" / "Tools" / "perfopt_cli.py")

            docs_dst = stage / "Plugin" / "GfxCore" / "Docs"
            for lang_code in ("en", "zh-CN", "ja", "ko"):
                src_ld = docs_dir / lang_code
                if src_ld.is_dir():
                    dst_ld = docs_dst / lang_code
                    dst_ld.mkdir(parents=True, exist_ok=True)
                    for dp in sorted([*src_ld.glob("*.md"), *src_ld.glob("EFFECT_FIELD_DECISIONS.csv"), *src_ld.glob("CONTROLS_REVIEW.csv")]):
                        shutil.copy2(dp, dst_ld / dp.name)
            for image in sorted((docs_dir / "assets").glob("showcase_*.png")):
                _copy_required(image, docs_dst / "assets" / image.name)
            for rp in sorted(repo_root.glob("README*.md")):
                _copy_required(rp, docs_dst / rp.name)
            for extra_doc in ("LICENSE", "THIRD_PARTY_LICENSES.md", "CHANGELOG.md"):
                ep = repo_root / extra_doc
                if ep.is_file():
                    _copy_required(ep, docs_dst / ep.name)

            # Copy all Script/ files cleanly (skipping forbidden extensions/names)
            for preset in sorted((repo_root / "Preset" / "Aul2Box").glob("*.object")):
                _copy_required(preset, stage / "Preset" / "Aul2Box" / preset.name)
            for sample in sorted((repo_root / "Examples").glob("*.aup2")):
                _copy_required(sample, stage / "Plugin" / "GfxCore" / "Examples" / sample.name)
            for name in ("README.md", "Gallery.html"):
                sample = repo_root / "Examples" / name
                if sample.is_file():
                    _copy_required(sample, stage / "Plugin" / "GfxCore" / "Examples" / name)
            previews_dir = repo_root / "Examples" / "Previews"
            if previews_dir.is_dir():
                for gif in sorted(previews_dir.glob("*.gif")):
                    _copy_required(gif, stage / "Plugin" / "GfxCore" / "Examples" / "Previews" / gif.name)
            for sp in sorted(script_dir.rglob("*")):
                if sp.is_file() and sp.suffix.lower() not in FORBIDDEN_EXTS and sp.name.lower() not in FORBIDDEN_NAMES:
                    _copy_required(sp, stage / "Script" / sp.relative_to(script_dir))

            sdk_sample_cnt = _copy_sdk_samples(repo_root, stage)
            _copy_langs(repo_root, stage, ("Aul2Box_Pack", "Aul2Box_Plugins", "GfxCore", "PerfOpt", "ExEdit_Plus"))

            pkg_name = f"Aul2Box Complete {version} — All-in-One Studio Plugins, Scripts & 4-Language Localization"
            pkg_info = (
                f"Aul2Box Complete {version} — {aux_count} x64 .aux2 hubs ({stats.total_dxbc} DXBC) + "
                f"aul2box_core.mod2 + aul2box.lua + aul2_sdk.lua + @Aul2Box_Shader.anm2 ({stats.shader_hub_count} HLSL) + "
                f"all {stats.user_script_files} user scripts ({stats.user_sections} items, "
                f"{stats.total_embedded_hlsl} HLSL) + {stats.aul2_count} 4-lang .aul2 packs + CLI & docs"
            )
            pkg_txt = (
                f"Aul2Box Complete {version} — All-in-One AviUtl2 Distribution\n"
                f"=========================================================\n"
                f"Repository: {REPO_URL}\n"
                f"Everything in one drag-and-drop installer (strict AviUtl2 8-root compliant):\n"
                f"1. All {aux_count} x64 .aux2 native plugins ({stats.total_dxbc} embedded DXBC including Script2 cache) + "
                f"Script/aul2box_core.mod2\n"
                f"2. Unified Script/aul2box.lua + Public Script/aul2_sdk.lua + "
                f"Script/@Aul2Box_Shader.anm2 ({stats.shader_hub_count} HLSL 5.0 shaders)\n"
                f"3. All {stats.user_script_files} user scripts ({stats.user_sections} selectable items): "
                f"{stats.pack_bundles} [Aul2Box_Pack] ({stats.pack_sections} @) + "
                f"{stats.exedit_files} [ExEdit_Plus] ({stats.exedit_sections} hidden) + "
                f"{stats.companion_scripts} plugin companions "
                f"({stats.total_embedded_hlsl} embedded HLSL 5.0 shaders total)\n"
                f"4. All {stats.aul2_count} .aul2 language packs (Default / English / 简体中文 / 한국어)\n"
                f"5. Presets in Preset/Aul2Box and projects in Plugin/GfxCore/Examples/Gallery.html\n"
                f"6. Offline CLI at Plugin/PerfOpt/Tools/perfopt_cli.py, docs at Plugin/GfxCore/Docs/"
                + (f", and {sdk_sample_cnt} SDK samples at Plugin/GfxCore/SDK_Samples/\n" if sdk_sample_cnt else "\n")
            )
        else:
            raise ValueError(f"Unknown tier: {tier}")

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


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Build and validate Aul2Box 4-tier AviUtl2 .au2pkg.zip installers."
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
        help="Output directory for .au2pkg.zip files (default: repo root).",
    )
    parser.add_argument(
        "--version",
        default="v1.0.0",
        help="Release version tag, e.g. v1.0.0 (default: v1.0.0).",
    )
    parser.add_argument(
        "--tiers",
        nargs="+",
        choices=["PerfOpt", "Core", "Studio", "Complete"],
        default=["PerfOpt", "Core", "Studio", "Complete"],
        help="Package tiers to build (default: all 4).",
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
        help="Validate one or more existing .au2pkg.zip archives without building.",
    )
    args = parser.parse_args(argv)

    if args.validate_only:
        all_ok = True
        for zp in args.validate_only:
            errs, warns, cnt = validate_au2pkg(zp)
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

    print(
        f"[Aul2Box Package Builder] version={version} | .aux2={len(stats.aux2_files)} "
        f"({stats.total_dxbc} DXBC) | mod2={'OK' if stats.has_core_mod2 else 'MISSING'} | "
        f"scripts={stats.user_script_files} ({stats.user_sections} items, "
        f"{stats.total_embedded_hlsl} HLSL) | .aul2={stats.aul2_count}"
    )

    built_paths: list[Path] = []
    all_ok = True
    for tier in args.tiers:
        try:
            zp, errs, warns, cnt = build_tier(tier, repo_root, out_dir, version, stats)
        except Exception as exc:
            print(f"[FAIL] Aul2Box_{tier}_{version}.au2pkg.zip: {exc}", file=sys.stderr)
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
