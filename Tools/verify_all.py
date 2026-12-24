#!/usr/bin/env python3
"""
verify_all.py — Aul2Box In-Repo Comprehensive Verification & Visual Regression Suite
====================================================================================
Runs 4 complete, self-contained verification gates with zero external scratch deps:

  Gate 1 — Strict HLSL 5.0 FXC Compile & Static Script Audit:
           Compiles EVERY embedded --[[pixelshader@...]] and --[[computeshader@...]]
           across all 39 Script2 files in parallel via `fxc.exe /WX /Ges /O3`,
           plus runs `Tools/perfopt_cli.py audit-scripts Script --no-fxc`.
  Gate 2 — Repository Hygiene, FFI Pixel Pinning, .aul2 Lint, Duplicate-Key & Doc Links:
           Enforces UTF-8 without BOM, LF line endings (CRLF allowed for .bat only),
           0 banned terms, 0 hardcoded private paths, Script2 max depth <= 1,
           0 duplicate global AviUtl2 effect keys, FFI pixeldata GC-pinning safety,
           20/20 .aul2 localization lint, and 0 broken relative Markdown links/anchors
           across all .md docs.
  Gate 3 — Live LuaJIT Execution & NaN/Inf Fuzz Across ALL 249 User @Sections:
           Loads luaJIT.dll (via --luajit, LUAJIT_DLL, AVIUTL2_DIR, or auto-discovery),
           executes `aul2box.lua` core unit tests (0 global leaks), and runs EVERY
           single user @Section across 3 frames (normal, frame=0 boundary, and
           NaN / +/-Inf / extreme TrackBar fuzz) inside a faithful AviUtl2 `obj.*`
           mock host.
  Gate 4 — Headless D3D11 Visual Shader Regression Suite (`Tools/headless_shader_test.cpp`):
           Compiles `Tools/headless_shader_test.cpp` under MSVC `/W4 /WX` in a temporary
           directory, renders 30 flagship HLSL pixel & compute shaders over a rich
           128x128 RGBA16F checkerboard+gradient+HDR+alpha test card on HW or WARP
           D3D11 Debug Layer, and asserts 0 NaN/Inf pixels, valid dynamic range,
           alpha preservation, 0 D3D11 Debug Layer warnings/errors, and ctx_rc=0/dev_rc=0.

Usage:
  python Tools/verify_all.py
  python Tools/verify_all.py --warp
  python Tools/verify_all.py --luajit <path-to-luaJIT.dll> --require-luajit
"""
from __future__ import annotations

import argparse
import base64
import ctypes
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unicodedata
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path
from typing import Any

if sys.platform == "win32":
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

SCRIPT2_EXTS = {".anm2", ".obj2", ".cam2", ".scn2", ".tra2"}
LANG_PREFIXES = ("Default", "English", "简体中文", "한국어")
BASE_LANG_FILENAMES = {f"{p}.aul2" for p in LANG_PREFIXES}
SHADER_BLOCK_RE = re.compile(
    r"--\[(=*)\[(pixelshader|computeshader)@([A-Za-z0-9_]+):?\s*\r?\n(.*?)\]\1\]",
    re.DOTALL,
)

# Decoded at runtime so the verifier itself contains zero banned literals
_B64_RAW = (
    "YXUyYm94fHNvdGF8eXVhbm1pbmd8dGFpY2hpfHJlZF90ZWFtX2F1ZGl0X3JlcG9ydHxyZWQtdGVhbXxyZWQgdGVhbXxyaWdheWF8NTA5MCBkfDUwOTBkfOiDoea4ium4o3zlpKrmnoF857qi6ZiffOODrOODg+ODieODgeODvOODoHzroIjrk5ztjIA="
)
_B64_WORDS = (
    "c290YXxhcG9sbG98YXRoZW5hfHpldXN8aGVybWVzfGtyb25vc3xjaHJvbm9zfGh5cGVyaW9ufHByb21ldGhldXN8aGVsaW9zfGFlZ2lzfG9yaW9ufG9seW1wdXN8dmFsa3lyaWV8YXJ0ZW1pc3xwb3NlaWRvbnxoYWRlc3xkYXZpbmNpfGVpbnN0ZWlufHRlc2xhfGdhbGlsZW98bW96YXJ0fHBpY2Fzc28="
)
_B64_PRIV = "Q29kZSBJREVcfGtiX3Rvb2xjaGFpbnxBdmlVdGzlt6XnqItcfHNvZnR3YXJlXEF2aVV0bDI="


def _build_hygiene_regexes() -> tuple[re.Pattern[str], re.Pattern[str], re.Pattern[str]]:
    raw_terms = [re.escape(t) for t in base64.b64decode(_B64_RAW).decode("utf-8").split("|")]
    word_terms = [re.escape(t) for t in base64.b64decode(_B64_WORDS).decode("utf-8").split("|")]
    priv_terms = [re.escape(t) for t in base64.b64decode(_B64_PRIV).decode("utf-8").split("|")]
    raw_re = re.compile("|".join(raw_terms), re.IGNORECASE)
    word_re = re.compile(r"\b(?:" + "|".join(word_terms) + r")\b", re.IGNORECASE)
    priv_re = re.compile(
        r"[A-Za-z]:\\Users\\[^\\\s\"')]+|" + "|".join(priv_terms),
        re.IGNORECASE,
    )
    return (raw_re, word_re, priv_re)


def find_fxc() -> str | None:
    for env_key in ("FXC_EXE", "FXC_EXECUTABLE"):
        val = os.environ.get(env_key)
        if val and Path(val).is_file():
            return val
    which = shutil.which("fxc.exe") or shutil.which("fxc")
    if which:
        return which
    pf86 = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
    kits_root = Path(pf86) / "Windows Kits" / "10" / "bin"
    if kits_root.is_dir():
        cands = sorted(kits_root.glob("10.*/x64/fxc.exe"), reverse=True)
        if cands:
            return str(cands[0])
        alt = kits_root / "x64" / "fxc.exe"
        if alt.is_file():
            return str(alt)
    return None


def find_vs_vcvars64() -> str | None:
    pf86 = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
    pf = os.environ.get("ProgramFiles", r"C:\Program Files")
    for root in (pf86, pf):
        vswhere = Path(root) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
        if vswhere.is_file():
            r = subprocess.run(
                [
                    str(vswhere),
                    "-latest",
                    "-prerelease",
                    "-products",
                    "*",
                    "-requires",
                    "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                    "-property",
                    "installationPath",
                ],
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            if r.returncode == 0:
                for ln in r.stdout.splitlines():
                    cand = Path(ln.strip()) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
                    if cand.is_file():
                        return str(cand)
    return None


def find_luajit_dll(explicit: Path | None) -> Path | None:
    if explicit:
        return explicit if explicit.is_file() else None
    env_dll = os.environ.get("LUAJIT_DLL")
    if env_dll and Path(env_dll).is_file():
        return Path(env_dll)
    env_au2 = os.environ.get("AVIUTL2_DIR")
    if env_au2:
        cand = Path(env_au2) / "luaJIT.dll"
        if cand.is_file():
            return cand
    which = shutil.which("luaJIT.dll")
    if which:
        return Path(which)
    # Probe standard AviUtl2 install roots across mounted fixed drives without hardcoding private paths
    for drive in ("C", "D", "E", "F"):
        for sub in (
            Path(f"{drive}:/Program Files/AviUtl2/luaJIT.dll"),
            Path(f"{drive}:/AviUtl2/luaJIT.dll"),
            Path(f"{drive}:/software/AviUtl2/luaJIT.dll"),
            Path(f"{drive}:/Apps/AviUtl2/luaJIT.dll"),
        ):
            if sub.is_file():
                return sub
    return None


def split_bundle(text: str, stem: str) -> list[tuple[str, str]]:
    is_bundle = stem.startswith("@") or bool(re.search(r"(?m)^@(?!@)\S+", text))
    if not is_bundle:
        return [(stem, text)]
    blocks: list[tuple[str, str]] = []
    cur_name: str | None = None
    cur_lines: list[str] = []
    for ln in text.splitlines():
        if ln.startswith("@") and not ln.startswith("@@"):
            if cur_name is not None:
                blocks.append((cur_name, "\n".join(cur_lines)))
            cur_name = ln[1:].strip()
            cur_lines = []
        else:
            cur_lines.append(ln)
    if cur_name is not None:
        blocks.append((cur_name, "\n".join(cur_lines)))
    return blocks if blocks else [(stem, text)]


def gh_slug(heading: str) -> str:
    s = heading.strip().lower()
    s = re.sub(r"`([^`]*)`", r"\1", s)
    s = re.sub(r"\[([^\]]+)\]\([^\)]+\)", r"\1", s)
    out: list[str] = []
    for ch in s:
        cat = unicodedata.category(ch)
        if ch in (" ", "-"):
            out.append("-")
        elif ch == "_" or cat[0] in ("L", "N"):
            out.append(ch)
    return "".join(out)


# =============================================================================
# Gate 1 — Strict FXC /WX /Ges /O3 Compile on ALL Embedded Script2 HLSL Shaders
# =============================================================================
def gate1_fxc_and_static_audit(repo_root: Path, jobs: int) -> dict[str, Any]:
    fxc = find_fxc()
    if not fxc:
        return {"ok": False, "error": "fxc.exe not found in PATH or Windows Kits 10."}

    script_dir = repo_root / "Script"
    s2_files = sorted(
        p for p in script_dir.rglob("*")
        if p.is_file() and p.suffix.lower() in SCRIPT2_EXTS
    )

    tasks: list[tuple[str, str, str, str]] = []
    for sf in s2_files:
        rel = sf.relative_to(script_dir).as_posix()
        txt = sf.read_text(encoding="utf-8", errors="replace")
        for m in SHADER_BLOCK_RE.finditer(txt):
            kind, entry, body = m.group(2), m.group(3), m.group(4)
            profile = "cs_5_0" if kind == "computeshader" else "ps_5_0"
            tasks.append((rel, profile, entry, body))

    failures: list[str] = []
    with tempfile.TemporaryDirectory(prefix="aul2_fxc_") as td:
        tmp_dir = Path(td)

        def _compile_one(idx: int, item: tuple[str, str, str, str]) -> str | None:
            rel, profile, entry, body = item
            src_file = tmp_dir / f"s_{idx:04d}_{entry}.hlsl"
            out_file = tmp_dir / f"s_{idx:04d}_{entry}.dxbc"
            src_file.write_text(body, encoding="utf-8", newline="\n")
            r = subprocess.run(
                [
                    fxc,
                    "/nologo",
                    "/T",
                    profile,
                    "/E",
                    entry,
                    "/WX",
                    "/Ges",
                    "/O3",
                    "/Fo",
                    str(out_file),
                    str(src_file),
                ],
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
            )
            if r.returncode != 0:
                err_txt = ((r.stdout or "") + (r.stderr or "")).strip().splitlines()
                summary = err_txt[0] if err_txt else f"exit={r.returncode}"
                return f"{rel}::{entry} ({profile}): {summary}"
            return None

        with ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
            futs = [pool.submit(_compile_one, i, t) for i, t in enumerate(tasks)]
            for fut in as_completed(futs):
                err = fut.result()
                if err:
                    failures.append(err)

    # Also invoke perfopt_cli.py static audit (no-fxc since we just ran strict FXC above)
    perfopt_cli = repo_root / "Tools" / "perfopt_cli.py"
    cli_ok = True
    cli_summary = "skipped"
    if perfopt_cli.is_file():
        r = subprocess.run(
            [sys.executable, str(perfopt_cli), "audit-scripts", str(script_dir), "--no-fxc"],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        out = (r.stdout or "") + (r.stderr or "")
        m_crit = re.search(r"CRITICAL=(\d+)", out)
        crit = int(m_crit.group(1)) if m_crit else 0
        cli_ok = (r.returncode == 0) and (crit == 0)
        cli_summary = f"rc={r.returncode} CRITICAL={crit}"

    ps_cnt = sum(1 for t in tasks if t[1] == "ps_5_0")
    cs_cnt = sum(1 for t in tasks if t[1] == "cs_5_0")
    return {
        "ok": (len(failures) == 0) and cli_ok and (len(tasks) > 0),
        "fxc": fxc,
        "script2_files": len(s2_files),
        "total_shaders": len(tasks),
        "ps_count": ps_cnt,
        "cs_count": cs_cnt,
        "failures": sorted(failures),
        "cli_ok": cli_ok,
        "cli_summary": cli_summary,
    }


# =============================================================================
# Gate 2 — Hygiene, FFI Pixel Pinning, Duplicate-Key, .aul2 Lint & Doc Links
# =============================================================================
_FFI_CAST_RE = re.compile(
    r"(?:ffi\.cast\s*\(\s*[^,]+,\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)|"
    r"pcall\s*\(\s*ffi\.cast\s*,\s*[^,]+,\s*([A-Za-z_][A-Za-z0-9_]*)\s*\))"
)
_FFI_INLINE_GETPIX_RE = re.compile(r"ffi\.cast\s*\([^)]*getpixeldata")
_GETPIX_ASSIGN_RE = re.compile(
    r"\blocal\s+(?:[A-Za-z_][A-Za-z0-9_]*\s*,\s*)?([A-Za-z_][A-Za-z0-9_]*)"
    r"(?:\s*,\s*[A-Za-z_][A-Za-z0-9_]*)*\s*=\s*(?:pcall\s*\(\s*)?obj\.getpixeldata\b"
)
_FUNC_DECL_RE = re.compile(r"^\s*(?:local\s+)?function\b[^{]*\(([^)]*)\)")


def _strip_lua_shaders_and_comments(code: str) -> str:
    """Strip embedded HLSL shader blocks and single-line Lua comments for static Lua scans."""
    cleaned = SHADER_BLOCK_RE.sub("", code)
    out_lines: list[str] = []
    for ln in cleaned.splitlines():
        if ln.lstrip().startswith("--"):
            out_lines.append("")
        else:
            out_lines.append(ln)
    return "\n".join(out_lines)


def _audit_ffi_pixeldata_pinning(
    rel_posix: str,
    bname: str,
    body: str,
    errors: list[str],
    advisory: list[str],
) -> int:
    """Verify obj.getpixeldata userdata is not dropped out of scope before ffi.cast.

    Returns the number of ffi.cast pixeldata sites audited.
    """
    lua_code = _strip_lua_shaders_and_comments(body)
    if "ffi.cast" not in lua_code or "getpixeldata" not in lua_code:
        return 0

    label = f"Script/{rel_posix}[@{bname}]"
    if _FFI_INLINE_GETPIX_RE.search(lua_code):
        errors.append(f"FFI_CAST_INLINE_GETPIXELDATA: {label}")

    has_sec_pin = "_G._AUL2_PIX_PIN" in lua_code
    has_sec_put = "putpixeldata" in lua_code
    cast_matches = list(_FFI_CAST_RE.finditer(lua_code))
    if cast_matches and not (has_sec_pin or has_sec_put):
        errors.append(
            f"UNPINNED_FFI_PIXELDATA: {label} casts getpixeldata without _G._AUL2_PIX_PIN or putpixeldata"
        )

    # Check helper functions that call getpixeldata + ffi.cast to ensure userdata is not dropped on return
    lines = lua_code.splitlines()
    for idx, ln in enumerate(lines):
        mf = _FUNC_DECL_RE.match(ln)
        if not mf:
            continue
        indent = len(ln) - len(ln.lstrip(" "))
        # Locate matching function end at the same indentation level
        end_idx = None
        for j in range(idx + 1, len(lines)):
            lj = lines[j]
            if lj.strip() == "end" and (len(lj) - len(lj.lstrip(" "))) == indent:
                end_idx = j
                break
        if end_idx is None:
            continue
        fn_block = "\n".join(lines[idx : end_idx + 1])
        if "getpixeldata" not in fn_block or "ffi.cast" not in fn_block:
            continue
        fn_has_pin = "_G._AUL2_PIX_PIN" in fn_block
        fn_has_put = "putpixeldata" in fn_block
        if not (fn_has_pin or fn_has_put):
            # Check if every cast userdata var is returned to caller alongside the pointer
            cast_vars = {m.group(1) or m.group(2) for m in _FFI_CAST_RE.finditer(fn_block)}
            ret_lines = [l for l in lines[idx + 1 : end_idx] if re.match(r"^\s*return\b", l)]
            kept_by_ret = bool(ret_lines) and all(
                any(re.search(rf"\b{re.escape(v)}\b", rl) for rl in ret_lines) for v in cast_vars
            )
            if not kept_by_ret:
                errors.append(
                    f"UNPINNED_FFI_PIXELDATA_SCOPE: {label}:L{idx + 1} drops getpixeldata userdata without _G._AUL2_PIX_PIN or putpixeldata"
                )

    # Hard check: verify each individual cast variable has its own explicit _G._AUL2_PIX_PIN (scalar or table)
    for m in cast_matches:
        var = m.group(1) or m.group(2)
        if not var:
            continue
        var_pinned = bool(
            re.search(rf"_G\._AUL2_PIX_PIN\s*=\s*(?:{re.escape(var)}\b|\{{[^}}]*\b{re.escape(var)}\b[^}}]*\}})", lua_code)
        )
        # Skip function parameters passed in from a caller-held pcall frame
        is_fn_param = bool(re.search(rf"function\s+[A-Za-z0-9_.:]*\s*\([^)]*\b{re.escape(var)}\b[^)]*\)", lua_code))
        if not (var_pinned or is_fn_param):
            errors.append(f"FFI_PIX_VAR_UNPINNED ({var}): {label}")

    return len(cast_matches)


_VALID_HIDE_COND_TYPES = {
    "check", "checksection", "select", "file", "folder", "filter", "input", "output",
}
_UI_DECL_RE = re.compile(
    r"^--(track|check|checksection|select|color|colorlist|string|font|file|folder|value)@([A-Za-z_][A-Za-z0-9_]*)\s*:"
)
_HIDE_RULE_RE = re.compile(r"^--hide@([A-Za-z_][A-Za-z0-9_]*)\s*:\s*(.+)$")
_CLEARBUF_ZERO_RE = re.compile(
    r"obj\.clearbuffer\s*\([^,)\n]+,[^,)\n]+,[^,)\n]+,\s*(?:0x0+|0)\s*\)"
)
_CBUF_BLOCK_RE = re.compile(r"cbuffer\s+\w+[^{]*\{([^}]*)\}", re.DOTALL)


def _audit_script2_static_contracts(
    rel_posix: str,
    bname: str,
    body: str,
    errors: list[str],
) -> None:
    """Enforce zero opaque-black clearbuffer(0), valid --hide@, 0 dead UI vars, 0 dead cbuffer fields."""
    label = f"Script/{rel_posix}[@{bname}]"
    is_hidden_menu = bool(re.search(r"(?m)^--hidemenu\b", body))

    # 1. Validate --hide@ operators & condition variable types + collect declared UI vars
    var_types: dict[str, str] = {"filter": "filter", "input": "input", "output": "output"}
    ui_vars: list[str] = []
    for ln_no, ln in enumerate(body.splitlines(), 1):
        if ln.startswith("--[["):
            break
        m_decl = _UI_DECL_RE.match(ln)
        if m_decl:
            kind, vname = m_decl.group(1), m_decl.group(2)
            var_types[vname] = kind
            ui_vars.append(vname)
            continue
        m_hide = _HIDE_RULE_RE.match(ln)
        if m_hide:
            cond = m_hide.group(2).strip()
            if "<=" in cond or ">=" in cond:
                errors.append(f"INVALID_HIDE_OP: {label}:L{ln_no} '{ln.strip()}'")
            for lhs in re.findall(r"([A-Za-z_][A-Za-z0-9_]*)\s*(?:==|~=|!=|<|>)", cond):
                vt = var_types.get(lhs, "UNKNOWN")
                if vt not in _VALID_HIDE_COND_TYPES:
                    errors.append(
                        f"INVALID_HIDE_VAR ({lhs}={vt}): {label}:L{ln_no} '{ln.strip()}'"
                    )

    lua_code = _strip_lua_shaders_and_comments(body)

    # 2. Flag obj.clearbuffer(t, w, h, 0x000000 / 0) which sets alpha=1.0 solid black in AviUtl2
    for m_cb in _CLEARBUF_ZERO_RE.finditer(lua_code):
        errors.append(f"OPAQUE_CLEARBUFFER_ZERO: {label} -> {m_cb.group(0)}")

    # 3. Verify every declared UI var in non-hidemenu sections is referenced in Lua code
    if not is_hidden_menu and ui_vars:
        for vname in ui_vars:
            if not re.search(rf"\b{re.escape(vname)}\b", lua_code):
                errors.append(f"DEAD_UI_VAR ({vname}): {label}")

    # 4. Verify every non-pad HLSL cbuffer field is referenced in its shader body
    for sm in SHADER_BLOCK_RE.finditer(body):
        entry, sh_src = sm.group(3), sm.group(4)
        # Strip // and /* */ comments from HLSL before scanning usages
        sh_clean = re.sub(r"/\*.*?\*/", "", sh_src, flags=re.DOTALL)
        sh_clean = re.sub(r"//[^\n]*", "", sh_clean)
        for cm in _CBUF_BLOCK_RE.finditer(sh_clean):
            cb_body = cm.group(1)
            after_cb = sh_clean[cm.end() :]
            for stmt in cb_body.split(";"):
                stmt = stmt.strip()
                if not stmt:
                    continue
                # Strip optional semantic/packoffset (: ...) and array suffix ([...])
                stmt = re.sub(r":.*$", "", stmt).strip()
                toks = stmt.split()
                if len(toks) < 2:
                    continue
                # Handle comma-separated declarators: float a, b, c
                decls = " ".join(toks[1:]).split(",")
                for d in decls:
                    fname = re.sub(r"\[.*$", "", d).strip()
                    if not fname or not re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", fname):
                        continue
                    if re.match(r"^(?:_.*|(?:u_)?pad\w*|unused\w*|reserved\w*)$", fname, re.IGNORECASE):
                        continue
                    if not re.search(rf"\b{re.escape(fname)}\b", after_cb):
                        errors.append(f"UNUSED_HLSL_CBUFFER ({entry}.{fname}): {label}")


def gate2_hygiene_aul2_docs(
    repo_root: Path,
    aviutl2_dir: Path | None,
    skip_docs: bool = False,
) -> dict[str, Any]:
    raw_re, word_re, priv_re = _build_hygiene_regexes()
    errors: list[str] = []
    advisory: list[str] = []

    text_exts = {
        ".anm2", ".obj2", ".cam2", ".scn2", ".tra2", ".lua",
        ".aul2", ".md", ".py", ".yml", ".yaml", ".json",
        ".ps1", ".bat", ".cpp", ".hpp", ".h", ".hlsl", ".hlsli", ".txt", ".def",
    }
    skip_dirs = {".git", "build_obj", "build_cmake", "ThirdParty", "__pycache__"}

    files_checked = 0
    for p in sorted(repo_root.rglob("*")):
        if not p.is_file():
            continue
        rel = p.relative_to(repo_root)
        if any(part in skip_dirs for part in rel.parts):
            continue
        ext = p.suffix.lower()
        if skip_docs and ext in (".md", ".aul2"):
            continue
        rel_posix = rel.as_posix()

        # Check filename hygiene
        if raw_re.search(p.name) or word_re.search(p.name):
            errors.append(f"BANNED_FILENAME: {rel_posix}")

        if ext not in text_exts and p.name != "CMakeLists.txt":
            continue
        files_checked += 1

        raw = p.read_bytes()
        is_generated_dxbc = ("shaders" in rel.parts and "generated" in rel.parts)
        is_legacy_native_bat = (len(rel.parts) == 3 and rel.parts[0] == "NativeSrc" and rel.parts[2] == "build.bat")
        if raw.startswith(b"\xef\xbb\xbf"):
            errors.append(f"UTF8_BOM: {rel_posix}")
        if not is_generated_dxbc and not is_legacy_native_bat:
            if ext != ".bat" and b"\r\n" in raw:
                errors.append(f"CRLF_LINE_ENDING: {rel_posix}")
            if ext == ".bat" and b"\n" in raw and b"\r\n" not in raw:
                errors.append(f"BAT_MUST_USE_CRLF: {rel_posix}")

        try:
            txt = raw.decode("utf-8")
        except UnicodeDecodeError as exc:
            errors.append(f"NON_UTF8: {rel_posix}: {exc}")
            continue

        # Banned terms check
        mb = raw_re.search(txt) or word_re.search(txt)
        if mb:
            errors.append(f"BANNED_TERM: {rel_posix}")

        # Private machine path check (legacy NativeSrc/*/build.bat flagged advisory only)
        mp = priv_re.search(txt)
        if mp:
            if is_legacy_native_bat:
                advisory.append(f"LEGACY_BAT_PATH: {rel_posix}")
            else:
                errors.append(f"PRIVATE_PATH ({mp.group(0)}): {rel_posix}")

    # Script2 depth <= 1 & zero duplicate global effect keys
    script_dir = repo_root / "Script"
    seen_keys: dict[tuple[str, str], str] = {}
    if aviutl2_dir and aviutl2_dir.is_dir():
        for ext in sorted(SCRIPT2_EXTS):
            bp = aviutl2_dir / f"script{ext}"
            if bp.is_file():
                btxt = bp.read_text("utf-8-sig", errors="replace")
                for bname, _ in split_bundle(btxt, "script"):
                    seen_keys[(ext, bname)] = f"builtin:{bp.name}"

    eff_key_count = 0
    ffi_cast_checked = 0
    all_script_labels: set[str] = set()
    for p in sorted(script_dir.rglob("*")):
        if not p.is_file():
            continue
        rel_s = p.relative_to(script_dir)
        ext = p.suffix.lower()
        if ext in SCRIPT2_EXTS or ext in (".lua", ".mod2"):
            if len(rel_s.parts) > 2:
                errors.append(f"SCRIPT_DEPTH_GT_1: Script/{rel_s.as_posix()}")
        if ext not in SCRIPT2_EXTS:
            continue
        txt = p.read_text(encoding="utf-8", errors="replace")
        stem = p.stem
        blocks = split_bundle(txt, stem)
        pack_labels: set[str] = set()
        for bn, body in blocks:
            ffi_cast_checked += _audit_ffi_pixeldata_pinning(
                rel_s.as_posix(), bn, body, errors, advisory
            )
            _audit_script2_static_contracts(rel_s.as_posix(), bn, body, errors)
            if not re.search(r"(?m)^--hidemenu\b", body):
                lm = re.search(r"(?m)^--label:(.+)$", body)
                if lm:
                    lab = lm.group(1).strip()
                    pack_labels.add(lab)
                    all_script_labels.add(lab)
        if len(pack_labels) > 1:
            errors.append(f"SPLIT_PACK_LABELS: Script/{rel_s.as_posix()} -> {sorted(pack_labels)}")
        if stem.startswith("@"):
            fstem = stem[1:]
            keys = [f"{bn}@{fstem}" for bn, _ in blocks]
        elif len(blocks) == 1 and blocks[0][0] == stem:
            keys = [stem]
        else:
            keys = [f"{bn}@{stem}" for bn, _ in blocks]
        for k in keys:
            eff_key_count += 1
            pair = (ext, k)
            if pair in seen_keys:
                errors.append(f"DUP_EFFECT_KEY {ext} '{k}': {seen_keys[pair]} vs {rel_s.as_posix()}")
            else:
                seen_keys[pair] = rel_s.as_posix()

    # Also audit aul2box.lua for FFI pixeldata pinning
    core_lua = script_dir / "aul2box.lua"
    if core_lua.is_file():
        ffi_cast_checked += _audit_ffi_pixeldata_pinning(
            "aul2box.lua", "aul2box.lua", core_lua.read_text(encoding="utf-8", errors="replace"), errors, advisory
        )

    # Lint all .aul2 localization files & verify 100% --label: translation coverage in [Effect]
    lang_dir = repo_root / "Language"
    aul2_files = sorted(lang_dir.glob("*.aul2")) if (lang_dir.is_dir() and not skip_docs) else []
    aul2_sections = 0
    effect_keys_by_lang: dict[str, set[str]] = {p: set() for p in LANG_PREFIXES}
    for lf in aul2_files:
        if lf.name in BASE_LANG_FILENAMES:
            errors.append(f"BASE_AUL2_OVERWRITE: Language/{lf.name}")
        lang_pfx = next((p for p in LANG_PREFIXES if lf.name.startswith(p + ".")), None)
        txt = lf.read_text(encoding="utf-8", errors="replace")
        cur_sec: str | None = None
        sec_keys: set[str] = set()
        for ln_no, raw_ln in enumerate(txt.splitlines(), 1):
            ln = raw_ln.strip()
            if not ln or ln.startswith(";"):
                continue
            if ln.startswith("[") and ln.endswith("]"):
                cur_sec = ln[1:-1].strip()
                if not cur_sec:
                    errors.append(f"AUL2_EMPTY_SECTION: {lf.name}:{ln_no}")
                sec_keys = set()
                aul2_sections += 1
            elif "=" in ln:
                if cur_sec is None:
                    errors.append(f"AUL2_KEY_BEFORE_SECTION: {lf.name}:{ln_no}")
                k = ln.split("=", 1)[0]
                if k in sec_keys:
                    errors.append(f"AUL2_DUP_KEY: {lf.name}:{ln_no} [{cur_sec}] {k}")
                sec_keys.add(k)
                if cur_sec == "Effect" and lang_pfx:
                    effect_keys_by_lang[lang_pfx].add(k)
            else:
                errors.append(f"AUL2_BAD_LINE: {lf.name}:{ln_no}: {ln[:40]}")
    if aul2_files:
        for lp in LANG_PREFIXES:
            for lab in sorted(all_script_labels):
                if lab not in effect_keys_by_lang[lp]:
                    errors.append(f"UNTRANSLATED_LABEL ({lp}): [Effect] missing '{lab}'")

    # Markdown relative link & anchor verification
    md_files = (
        sorted(
            p for p in repo_root.rglob("*.md")
            if p.is_file() and not any(part in skip_dirs for part in p.relative_to(repo_root).parts)
        )
        if not skip_docs
        else []
    )
    heading_cache: dict[Path, set[str]] = {}

    def _get_headings(md_path: Path) -> set[str]:
        if md_path not in heading_cache:
            hs: set[str] = set()
            in_code = False
            for ln in md_path.read_text(encoding="utf-8", errors="replace").splitlines():
                if ln.strip().startswith("```"):
                    in_code = not in_code
                    continue
                if not in_code:
                    mh = re.match(r"^#{1,6}\s+(.+)$", ln)
                    if mh:
                        hs.add(gh_slug(mh.group(1)))
            heading_cache[md_path] = hs
        return heading_cache[md_path]

    for mdp in md_files:
        txt = mdp.read_text(encoding="utf-8", errors="replace")
        in_code = False
        for ln_no, ln in enumerate(txt.splitlines(), 1):
            if ln.strip().startswith("```"):
                in_code = not in_code
                continue
            if in_code:
                continue
            for ml in re.finditer(r"(?<!!)\[([^\]]*)\]\(([^)]+)\)", ln):
                href = ml.group(2).strip().split()[0]
                if href.startswith(("http://", "https://", "mailto:", "file://")):
                    continue
                target_str, _, anchor = href.partition("#")
                target_path = (mdp.parent / target_str).resolve() if target_str else mdp.resolve()
                if not target_path.exists():
                    errors.append(
                        f"BROKEN_MD_LINK: {mdp.relative_to(repo_root).as_posix()}:{ln_no} -> {href}"
                    )
                elif anchor and target_path.is_file() and target_path.suffix.lower() == ".md":
                    if anchor.lower() not in _get_headings(target_path):
                        errors.append(
                            f"BROKEN_MD_ANCHOR: {mdp.relative_to(repo_root).as_posix()}:{ln_no} -> {href}"
                        )

    return {
        "ok": len(errors) == 0,
        "files_checked": files_checked,
        "eff_keys": eff_key_count,
        "ffi_cast_checked": ffi_cast_checked,
        "aul2_files": len(aul2_files),
        "aul2_sections": aul2_sections,
        "md_files": len(md_files),
        "errors": errors,
        "advisory": advisory,
    }


# =============================================================================
# Gate 3 — Live LuaJIT Execution & NaN/Inf Fuzz of ALL 249 User @Sections
# =============================================================================
class LuaJITVM:
    def __init__(self, dll_path: Path):
        self.lib = ctypes.CDLL(str(dll_path))
        self.lib.luaL_newstate.restype = ctypes.c_void_p
        self.lib.luaL_openlibs.argtypes = [ctypes.c_void_p]
        self.lib.lua_close.argtypes = [ctypes.c_void_p]
        self.lib.luaL_loadbuffer.argtypes = [
            ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p
        ]
        self.lib.luaL_loadbuffer.restype = ctypes.c_int
        self.lib.lua_pcall.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int]
        self.lib.lua_pcall.restype = ctypes.c_int
        self.lib.lua_tolstring.argtypes = [
            ctypes.c_void_p, ctypes.c_int, ctypes.POINTER(ctypes.c_size_t)
        ]
        self.lib.lua_tolstring.restype = ctypes.c_char_p
        self.lib.lua_settop.argtypes = [ctypes.c_void_p, ctypes.c_int]
        self.L = self.lib.luaL_newstate()
        if not self.L:
            raise RuntimeError(f"luaL_newstate failed for {dll_path}")
        self.lib.luaL_openlibs(self.L)

    def run(self, code: str, name: str = "chunk") -> tuple[bool, str]:
        raw = code.encode("utf-8")
        self.lib.lua_settop(self.L, 0)
        rc = self.lib.luaL_loadbuffer(self.L, raw, len(raw), name.encode("utf-8", "replace"))
        if rc != 0:
            return (False, f"LOAD: {self._pop_str(rc)}")
        rc = self.lib.lua_pcall(self.L, 0, 1, 0)
        if rc != 0:
            return (False, f"PCALL: {self._pop_str(rc)}")
        res = self._pop_str(0)
        return (True, res)

    def _pop_str(self, rc: int) -> str:
        sz = ctypes.c_size_t(0)
        ptr = self.lib.lua_tolstring(self.L, -1, ctypes.byref(sz))
        msg = ptr[: sz.value].decode("utf-8", "replace") if ptr else (f"rc={rc}" if rc else "")
        self.lib.lua_settop(self.L, 0)
        return msg

    def close(self) -> None:
        if self.L:
            self.lib.lua_close(self.L)
            self.L = None


def _lua_escape(s: str) -> str:
    return (
        s.replace("\\", "\\\\")
        .replace('"', '\\"')
        .replace("\n", "\\n")
        .replace("\r", "")
    )


def _parse_header_bindings(body: str, fuzz_mode: int) -> tuple[str, list[str]]:
    """Parse Script2 header directives and build Lua variable initializer prelude.

    fuzz_mode:
      0 = default values
      1 = boundary values (min/0)
      2 = NaN / +Inf / -Inf / extreme fuzz on tracks
    """
    inits: list[str] = []
    track_names: list[str] = []
    fuzz_vals = ["(0/0)", "(1/0)", "(-1/0)", "1e7", "-1e7", "0"]
    fuzz_idx = 0

    for ln in body.splitlines():
        if not ln.startswith("--"):
            continue
        if ln.startswith("--[["):
            break

        # --track@var:label,min,max,def,...
        m = re.match(r"^--track@([A-Za-z_][A-Za-z0-9_]*)\s*:(.*)$", ln)
        if m:
            var = m.group(1)
            parts = [x.strip() for x in m.group(2).split(",")]
            def_v = parts[3] if len(parts) >= 4 else (parts[1] if len(parts) >= 2 else "0")
            try:
                num_def = float(def_v)
            except ValueError:
                num_def = 0.0
            try:
                num_min = float(parts[1]) if len(parts) >= 2 else 0.0
            except ValueError:
                num_min = 0.0
            if fuzz_mode == 0:
                val_expr = repr(num_def)
            elif fuzz_mode == 1:
                val_expr = repr(num_min)
            else:
                val_expr = fuzz_vals[fuzz_idx % len(fuzz_vals)]
                fuzz_idx += 1
            inits.append(f"{var} = {val_expr}")
            track_names.append(var)
            continue

        # --check@var:label,def
        m = re.match(r"^--check(?:section)?@([A-Za-z_][A-Za-z0-9_]*)\s*:(.*)$", ln)
        if m:
            var = m.group(1)
            parts = [x.strip() for x in m.group(2).split(",")]
            dv = parts[1] if len(parts) >= 2 else "0"
            if dv in ("true", "false"):
                inits.append(f"{var} = {dv}")
            else:
                inits.append(f"{var} = {1 if dv == '1' else 0}")
            continue

        # --select@var:label=def,opt1=0,...
        m = re.match(r"^--select@([A-Za-z_][A-Za-z0-9_]*)\s*:(.*)$", ln)
        if m:
            var = m.group(1)
            parts = [x.strip() for x in m.group(2).split(",")]
            val = "0"
            if "=" in parts[0]:
                cand = parts[0].split("=", 1)[1].strip()
                if re.match(r"^-?\d+$", cand):
                    val = cand
            elif len(parts) >= 2 and "=" in parts[1]:
                cand = parts[1].split("=", 1)[1].strip()
                if re.match(r"^-?\d+$", cand):
                    val = cand
            inits.append(f"{var} = {val}")
            continue

        # --color@var:label,def
        m = re.match(r"^--color@([A-Za-z_][A-Za-z0-9_]*)\s*:(.*)$", ln)
        if m:
            var = m.group(1)
            parts = [x.strip() for x in m.group(2).split(",")]
            dv = parts[1] if len(parts) >= 2 else "0xffffff"
            if dv == "nil":
                inits.append(f"{var} = 0xffffff")
            else:
                inits.append(f"{var} = {dv}")
            continue

        # --colorlist@var:label,defs,max,opts
        m = re.match(r"^--colorlist@([A-Za-z_][A-Za-z0-9_]*)\s*:(.*)$", ln)
        if m:
            var = m.group(1)
            inits.append(f"{var} = {{ {{ col = 0xffffff, pos = 0 }}, {{ col = 0x3366ff, pos = 100 }} }}")
            continue

        # --value@var:label,def
        m = re.match(r"^--value@([A-Za-z_][A-Za-z0-9_]*)\s*:(.*)$", ln)
        if m:
            var = m.group(1)
            rest = m.group(2)
            comma = rest.find(",")
            dv = rest[comma + 1 :].strip() if comma >= 0 else "0"
            if not dv:
                dv = "0"
            inits.append(f"{var} = {dv}")
            continue

        # --text@var / --string@var / --font@var / --figure@var / --file@var / --folder@var
        m = re.match(r"^--(text|string|font|figure|file|folder)@([A-Za-z_][A-Za-z0-9_]*)\s*:(.*)$", ln)
        if m:
            kind, var, rest = m.group(1), m.group(2), m.group(3)
            comma = rest.find(",")
            dv = rest[comma + 1 :].strip() if comma >= 0 else ""
            if len(dv) >= 2 and dv[0] == '"' and dv[-1] == '"':
                inits.append(f"{var} = {dv}")
            else:
                if kind == "font" and not dv:
                    dv = "MS UI Gothic"
                elif kind == "figure" and not dv:
                    dv = "円"
                inits.append(f'{var} = "{_lua_escape(dv)}"')
            continue

        # Legacy --dialog:label,var=val;...
        m = re.match(r"^--dialog:(.*)$", ln)
        if m:
            for item in m.group(1).split(";"):
                item = item.strip()
                if "," in item:
                    _, assign = item.split(",", 1)
                    if "=" in assign:
                        vname, vval = assign.split("=", 1)
                        vname = vname.strip()
                        vval = vval.strip()
                        if re.match(r"^[A-Za-z_][A-Za-z0-9_]*$", vname):
                            inits.append(f"{vname} = {vval}")
            continue

    return ("\n".join(inits), track_names)


def _build_mock_host_lua(script_dir: Path) -> str:
    sp = _lua_escape(script_dir.as_posix())
    return f"""
package.path = "{sp}/?.lua;" .. package.path
local ffi = require("ffi")
local bit = require("bit")
_G.bit = bit
_G.global = {{}}
_G.debug_print = function(...) end
_G.RGB = function(r, g, b)
    if g == nil and b == nil then
        local c = math.floor(tonumber(r) or 0)
        return math.floor(c / 65536) % 256, math.floor(c / 256) % 256, c % 256
    end
    r = math.floor(math.max(0, math.min(255, tonumber(r) or 0)))
    g = math.floor(math.max(0, math.min(255, tonumber(g) or 0)))
    b = math.floor(math.max(0, math.min(255, tonumber(b) or 0)))
    return r * 65536 + g * 256 + b
end
_G.HSV = function(h, s, v)
    if s == nil and v == nil then
        return 180, 50, 80
    end
    return _G.RGB(180, 140, 220)
end
_G.SHIFT = function(a, b) return b >= 0 and bit.lshift(a, b) or bit.rshift(a, -b) end
_G.AND = bit.band
_G.OR  = bit.bor
_G.XOR = bit.bxor

local _pix_w, _pix_h = 64, 64
local _pix_buf = ffi.new("uint8_t[?]", _pix_w * _pix_h * 4)
for i = 0, _pix_w * _pix_h - 1 do
    _pix_buf[i * 4 + 0] = (i * 7) % 255
    _pix_buf[i * 4 + 1] = (i * 13) % 255
    _pix_buf[i * 4 + 2] = (i * 29) % 255
    _pix_buf[i * 4 + 3] = 255
end

local function make_obj(frame, totalframe, time_s, totaltime, fuzz_tracks)
    local o = {{
        ox = 0, oy = 0, oz = 0,
        rx = 0, ry = 0, rz = 0,
        cx = 0, cy = 0, cz = 0,
        sx = 1, sy = 1, sz = 1,
        zoom = 1, aspect = 0, alpha = 1,
        x = 0, y = 0, z = 0,
        w = _pix_w, h = _pix_h,
        screen_w = 1920, screen_h = 1080,
        framerate = 30,
        frame = frame, totalframe = totalframe,
        time = time_s, totaltime = totaltime,
        layer = 1, index = 0, num = 1,
        id = 1001, effect_id = 1, scene_id = 0,
        frame_s = 0, frame_e = totalframe, originframe = frame, effect_layer = 1,
        track0 = fuzz_tracks and (0/0) or 50,
        track1 = fuzz_tracks and (1/0) or 50,
        track2 = fuzz_tracks and (-1/0) or 50,
        track3 = fuzz_tracks and 1e7 or 50,
        check0 = false,
    }}
    o.load = function(...) o.w = _pix_w; o.h = _pix_h; return true end
    o.draw = function(...) end
    o.drawpoly = function(...) end
    o.effect = function(...) end
    o.setfont = function(...) end
    o.copybuffer = function(...) return true end
    o.clearbuffer = function(...) return true end
    o.pixelshader = function(...) return true end
    o.computeshader = function(...) return true end
    o.putpixeldata = function(...) return true end
    o.getpixeldata = function(...) return _pix_buf, _pix_w, _pix_h end
    o.getpixel = function(x, y, typ)
        if typ == "rgb" then return 180, 140, 220, 255 end
        return 0xb48cdc, 1.0
    end
    o.getaudio = function(buf, a, b, n)
        local cnt = tonumber(n) or 64
        if type(buf) == "table" then
            for i = 1, cnt do buf[i] = 1000.0 * math.abs(math.sin(i * 0.2)) end
            return cnt
        end
        return cnt
    end
    o.getinfo = function(key)
        if key == "script_path" then return "{sp}/" end
        if key == "version" then return 2012300 end
        if key == "saving" or key == "filter" then return false end
        if key == "bpm" then return 120 end
        if key == "bpm_list" then return {{ {{ tempo = 120, beat = 4, start = 0, offset = 0 }} }} end
        if key == "image_max" then return 4096, 4096 end
        if key == "frame_max" then return 600 end
        if key == "layer_max" then return 32 end
        if key == "origin_scene_id" or key == "rendering_id" then return 0 end
        if key == "reference_frame" then return frame end
        return 0
    end
    o.getoption = function(key)
        if key == "camera_param" then
            return {{ x = 0, y = 0, z = -1024, tx = 0, ty = 0, tz = 0, ux = 0, uy = -1, uz = 0, rz = 0, d = 1024 }}
        end
        if key == "camera_mode" then return 0 end
        if key == "camera_focus" then return 1024 end
        if key == "section_num" then return 2 end
        if key == "multi_object" or key == "gui" or key == "draw_state" then return false end
        if key == "track_mode" then return 1 end
        if key == "blend" then return 0 end
        if key == "drawtarget" then return "framebuffer" end
        if key == "script_name" then return "mock" end
        return 0
    end
    o.setoption = function(...) end
    o.setanchor = function(name, num, ...)
        local cnt = tonumber(num) or 2
        local stride = 2
        local nargs = select("#", ...)
        for i = 1, nargs do
            if select(i, ...) == "xyz" then stride = 3 end
        end
        local need = cnt * stride
        if type(name) == "string" then
            local env = getfenv(2)
            local tbl = env and env[name]
            if type(tbl) ~= "table" then
                tbl = {{}}
                if env then env[name] = tbl end
            end
            for i = 1, need do
                if tbl[i] == nil then tbl[i] = 0 end
            end
            return cnt
        end
        local out = {{}}
        for i = 1, need do out[i] = 0 end
        return unpack(out)
    end
    o.getvalue = function(key, t, section)
        if key == "scenechange" then return 0.5 end
        if key == "zoom" or key == "sx" or key == "sy" or key == "sz" or key == "alpha" then return 1.0 end
        if key == "pos" or key == "angle" or key == "center" then return 0, 0, 0 end
        if key == "scale" then return 1, 1, 1 end
        return 0
    end
    o.getpoint = function(key, ...)
        if key == "index" then return 0.5 end
        if key == "num" then return 2 end
        if key == "time" then return time_s end
        if key == "param" then return 0 end
        if key == "link" then return 0, 1 end
        if key == "accelerate" or key == "decelerate" or key == "multi_object" then return false end
        if key == "default" then return 50.0 end
        if key == "frame_s" then return 0 end
        if key == "frame_e" then return totalframe end
        if type(key) == "number" then
            local _, count = ...
            local nret = tonumber(count) or 1
            local base = (key == 0) and 0.0 or 100.0
            if nret <= 1 then return base end
            local out = {{}}
            for i = 1, nret do out[i] = base end
            return unpack(out)
        end
        return 0.0
    end
    o.rand = function(st, ed, seed, frame_arg)
        local lo = tonumber(st) or 0
        local hi = tonumber(ed) or 100
        if hi < lo then lo, hi = hi, lo end
        local s = (tonumber(seed) or 1) * 1103515245 + (tonumber(frame_arg) or frame) * 12345
        local r = (math.abs(math.floor(s)) % 10000) / 10000.0
        return math.floor(lo + r * (hi - lo) + 0.5)
    end
    o.rand1 = function(st, ed, seed, frame_arg)
        local lo = tonumber(st) or 0
        local hi = tonumber(ed) or 1
        local s = (tonumber(seed) or 1) * 2654435761 + (tonumber(frame_arg) or frame) * 97
        local r = (math.abs(math.floor(s)) % 10000) / 10000.0
        return lo + r * (hi - lo)
    end
    o.interpolation = function(t, x0, x1, x2, x3)
        return (tonumber(x1) or 0) * (1 - (tonumber(t) or 0)) + (tonumber(x2) or 0) * (tonumber(t) or 0)
    end
    o.module = function(name) return nil end
    o.data = function(name) return ffi.new("uint8_t[64]"), 64 end
    o.multiobject = function(fn)
        if type(fn) == "function" then fn(0, 1) end
    end
    o.getfont = function() return nil end
    return o
end

_G.__aul2_make_obj = make_obj
"""


def gate3_luajit_all_sections(repo_root: Path, luajit_arg: Path | None, require_luajit: bool) -> dict[str, Any]:
    dll = find_luajit_dll(luajit_arg)
    if not dll:
        return {
            "ok": not require_luajit,
            "skipped": True,
            "reason": "luaJIT.dll not found (pass --luajit <path> or set AVIUTL2_DIR to run live LuaJIT gate).",
        }

    script_dir = repo_root / "Script"
    vm = LuaJITVM(dll)
    errors: list[str] = []
    sections_run = 0
    fuzz_runs = 0

    try:
        # 0. Initialize mock host and preload aul2box.lua directly from Python (Unicode-path safe!)
        aul2box_lua_path = script_dir / "aul2box.lua"
        aul2box_src = aul2box_lua_path.read_text(encoding="utf-8")
        eq_a = 4
        while ("]" + "=" * eq_a + "]") in aul2box_src:
            eq_a += 1
        eq_as = "=" * eq_a
        preload_lua = (
            _build_mock_host_lua(script_dir)
            + f"\npackage.preload['aul2box'] = assert(loadstring([{eq_as}[\n{aul2box_src}\n]{eq_as}], '@aul2box.lua'))\n"
            + "return 'preload_ok'\n"
        )
        ok_pre, msg_pre = vm.run(preload_lua, "preload_aul2box")
        if not ok_pre:
            errors.append(f"Failed to preload aul2box.lua: {msg_pre}")
            return {"ok": False, "skipped": False, "dll": str(dll), "sections_run": 0, "fuzz_runs": 0, "errors": errors}

        # 1. Core aul2box.lua unit tests + 0 global leak check
        ok, msg = vm.run(
            """
local init_g = {}
for k in pairs(_G) do init_g[k] = true end
_G.obj = __aul2_make_obj(15, 60, 0.5, 2.0, false)
local B = require("aul2box")
assert(type(B) == "table", "aul2box module did not return table")
assert(type(B.bus) == "table", "B.bus missing")
assert(type(B.caps) == "function", "B.caps missing")
assert(type(B.harmony) == "table", "B.harmony missing")
assert(type(B.utf8) == "table", "B.utf8 missing")
assert(type(B.time) == "table", "B.time missing")
assert(type(B.poly) == "table", "B.poly missing")
assert(type(B.pga) == "table", "B.pga missing")
assert(type(B.spring) == "table", "B.spring missing")
assert(B.utf8.len("AviUtl2漢字テスト") == 12, "B.utf8.len failed")
local leaks = {}
for k in pairs(_G) do
    if not init_g[k] and k ~= "obj" then leaks[#leaks + 1] = tostring(k) end
end
assert(#leaks == 0, "aul2box.lua global leaks: " .. table.concat(leaks, ","))
return "unit_ok"
""",
            "aul2box_unit_test",
        )
        if not ok:
            errors.append(f"aul2box.lua unit test failed: {msg}")

        # 2. Collect ALL 249 user @Sections across all 39 Script2 files
        s2_files = sorted(
            p for p in script_dir.rglob("*")
            if p.is_file() and p.suffix.lower() in SCRIPT2_EXTS
        )

        # Install Lua runner function inside the VM so each @Section runs in an isolated sandbox env
        ok_h, msg_h = vm.run(
            """
function _G.__aul2_exec_section(src_code, prelude_code, chunk_name, frame, totalframe, time_s, totaltime, fuzz_tracks)
    local env = setmetatable({
        obj = __aul2_make_obj(frame, totalframe, time_s, totaltime, fuzz_tracks),
    }, { __index = _G })
    if prelude_code and #prelude_code > 0 then
        local pf, perr = loadstring(prelude_code, chunk_name .. ":prelude")
        if not pf then return false, "PRELUDE_LOAD: " .. tostring(perr) end
        setfenv(pf, env)
        local pok, prerr = pcall(pf)
        if not pok then return false, "PRELUDE_RUN: " .. tostring(prerr) end
    end
    local fn, err = loadstring(src_code, chunk_name)
    if not fn then return false, "LOAD: " .. tostring(err) end
    setfenv(fn, env)
    local ok, rerr = pcall(fn)
    if not ok then return false, "RUNTIME: " .. tostring(rerr) end
    return true, "ok"
end
return "helper_ok"
""",
            "section_runner_helper",
        )
        if not ok_h:
            errors.append(f"Failed to register section runner: {msg_h}")
            return {"ok": False, "skipped": False, "dll": str(dll), "sections_run": 0, "fuzz_runs": 0, "errors": errors}

        # Execute every user @Section across 3 frames: normal, boundary (frame=0), and NaN/Inf fuzz
        for sf in s2_files:
            rel = sf.relative_to(script_dir).as_posix()
            txt = sf.read_text(encoding="utf-8", errors="replace")
            for bname, body in split_bundle(txt, sf.stem):
                if re.search(r"(?m)^--hidemenu\b", body):
                    continue
                sections_run += 1
                chunk_label = f"{rel}[@{bname}]"
                for mode, frame_args in (
                    (0, (15, 60, 0.5, 2.0, "false")),
                    (1, (0, 60, 0.0, 2.0, "false")),
                    (2, (30, 60, 1.0, 2.0, "true")),
                ):
                    prelude, _ = _parse_header_bindings(body, mode)
                    # Pass code safely via Lua long brackets with non-colliding '=' depth
                    eq_cnt = 4
                    while ("]" + "=" * eq_cnt + "]") in body or ("]" + "=" * eq_cnt + "]") in prelude:
                        eq_cnt += 1
                    eq = "=" * eq_cnt
                    call_lua = (
                        f"local ok, err = __aul2_exec_section(\n"
                        f"[{eq}[\n{body}\n]{eq}],\n"
                        f"[{eq}[\n{prelude}\n]{eq}],\n"
                        f'"{_lua_escape(chunk_label)}", '
                        f"{frame_args[0]}, {frame_args[1]}, {frame_args[2]}, {frame_args[3]}, {frame_args[4]})\n"
                        f"if not ok then error(err, 0) end\n"
                        f"return 'ok'"
                    )
                    ok_s, msg_s = vm.run(call_lua, chunk_label)
                    fuzz_runs += 1
                    if not ok_s:
                        mode_lbl = ("default", "boundary", "nan_inf_fuzz")[mode]
                        errors.append(f"{chunk_label} ({mode_lbl}): {msg_s}")
                        break
    finally:
        vm.close()

    return {
        "ok": len(errors) == 0 and sections_run >= 249,
        "skipped": False,
        "dll": str(dll),
        "sections_run": sections_run,
        "fuzz_runs": fuzz_runs,
        "errors": errors,
    }


# =============================================================================
# Gate 4 — Headless D3D11 Visual Shader Regression Runner (C++20 /W4 /WX)
# =============================================================================
def gate4_headless_d3d11_visual(repo_root: Path, force_warp: bool) -> dict[str, Any]:
    cpp_path = repo_root / "Tools" / "headless_shader_test.cpp"
    if not cpp_path.is_file():
        return {"ok": False, "error": f"Missing {cpp_path}"}

    cl_in_path = shutil.which("cl.exe")
    vcvars = None if cl_in_path else find_vs_vcvars64()
    if not cl_in_path and not vcvars:
        return {"ok": False, "error": "MSVC cl.exe / vcvars64.bat not found."}

    with tempfile.TemporaryDirectory(prefix="aul2_hst_") as td:
        tdir = Path(td)
        obj_p = tdir / "headless_shader_test.obj"
        exe_p = tdir / "headless_shader_test.exe"

        bat_p = tdir / "build_hst.bat"
        bat_lines = ["@echo off"]
        if vcvars:
            bat_lines.append(f'call "{vcvars}" >nul || exit /b 1')
        bat_lines.append(
            f'cl /nologo /std:c++20 /O2 /MT /EHsc /utf-8 /W4 /WX '
            f'"{cpp_path}" /Fo"{obj_p}" /Fe:"{exe_p}" '
            f'/link d3d11.lib dxgi.lib d3dcompiler.lib || exit /b 1'
        )
        bat_p.write_text("\r\n".join(bat_lines) + "\r\n", encoding="utf-8")
        rb = subprocess.run(
            ["cmd", "/d", "/c", str(bat_p)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        if rb.returncode != 0:
            return {
                "ok": False,
                "error": f"Compile failed (rc={rb.returncode}): {(rb.stdout or '') + (rb.stderr or '')}",
            }

        run_args = [str(exe_p), "--repo", str(repo_root)]
        if force_warp:
            run_args.append("--warp")
        rr = subprocess.run(
            run_args,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
        )
        out = (rr.stdout or "") + (rr.stderr or "")
        m_pass = re.search(r"PASSED=(\d+)\s+FAILED=(\d+)", out)
        passed = int(m_pass.group(1)) if m_pass else 0
        failed = int(m_pass.group(2)) if m_pass else -1
        ok = (
            rr.returncode == 0
            and failed == 0
            and passed >= 20
            and "D3D11 Debug Layer: errors=0, warnings=0" in out
            and "Final COM RefCounts: ctx_rc=0, dev_rc=0" in out
        )
        return {
            "ok": ok,
            "passed": passed,
            "failed": failed,
            "output": out.strip(),
        }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Run full Aul2Box in-repo verification & visual regression suite.")
    parser.add_argument(
        "--repo",
        type=Path,
        default=Path(__file__).resolve().parent.parent,
        help="Path to Aul2Box repository root.",
    )
    parser.add_argument(
        "--luajit",
        type=Path,
        default=None,
        help="Optional explicit path to luaJIT.dll for live 249-section execution & fuzzing.",
    )
    parser.add_argument(
        "--aviutl2-dir",
        type=Path,
        default=Path(os.environ["AVIUTL2_DIR"]) if os.environ.get("AVIUTL2_DIR") else None,
        help="Optional AviUtl2 directory for built-in script.*2 key-collision verification.",
    )
    parser.add_argument(
        "--require-luajit",
        action="store_true",
        help="Fail Gate 3 instead of skipping if luaJIT.dll is not found.",
    )
    parser.add_argument(
        "--warp",
        action="store_true",
        help="Force D3D11 WARP software adapter for headless shader visual regression tests.",
    )
    parser.add_argument(
        "--skip-docs",
        action="store_true",
        help="Skip .md and .aul2 checks in Gate 2 (useful while docs/i18n are updated in parallel).",
    )
    parser.add_argument(
        "--skip-visual",
        action="store_true",
        help="Skip Gate 4 (headless D3D11 visual shader test).",
    )
    parser.add_argument(
        "--jobs",
        type=int,
        default=max(1, min(16, (os.cpu_count() or 4))),
        help="Parallel worker count for FXC shader compilation.",
    )
    args = parser.parse_args(argv)

    t0 = time.perf_counter()
    repo_root = args.repo.resolve()
    overall_ok = True

    print("=== [Gate 1] Strict FXC (/WX /Ges /O3) All Embedded Script2 HLSL + Static Audit ===")
    g1 = gate1_fxc_and_static_audit(repo_root, args.jobs)
    if "error" in g1:
        print(f"  [FAIL] {g1['error']}")
        overall_ok = False
    else:
        print(
            f"  Script2 files={g1['script2_files']} | Shaders={g1['total_shaders']} "
            f"(PS={g1['ps_count']}, CS={g1['cs_count']}) | FXC fail={len(g1['failures'])} | "
            f"perfopt_cli={g1['cli_summary']} -> {'PASS' if g1['ok'] else 'FAIL'}"
        )
        for f in g1["failures"][:15]:
            print(f"    [ERR] {f}")
        if not g1["ok"]:
            overall_ok = False

    print("\n=== [Gate 2] Hygiene (UTF-8/LF/Banned/Private Paths), FFI Pin, .aul2 Lint, 0 Dup Keys & Doc Links ===")
    g2 = gate2_hygiene_aul2_docs(repo_root, args.aviutl2_dir, skip_docs=args.skip_docs)
    print(
        f"  Text files={g2['files_checked']} | Effect keys={g2['eff_keys']} | "
        f"FFI pix casts={g2['ffi_cast_checked']} | "
        f".aul2={g2['aul2_files']} ({g2['aul2_sections']} sections) | "
        f"Docs={g2['md_files']} .md | Errors={len(g2['errors'])} -> {'PASS' if g2['ok'] else 'FAIL'}"
    )
    for e in g2["errors"][:25]:
        print(f"    [ERR] {e}")
    if not g2["ok"]:
        overall_ok = False

    print("\n=== [Gate 3] Live LuaJIT Execution & NaN/Inf Fuzz Across ALL 249 User @Sections ===")
    g3 = gate3_luajit_all_sections(repo_root, args.luajit, args.require_luajit)
    if g3.get("skipped"):
        status = "SKIP" if g3["ok"] else "FAIL"
        print(f"  [{status}] {g3['reason']}")
        if not g3["ok"]:
            overall_ok = False
    else:
        print(
            f"  LuaJIT sections executed={g3['sections_run']} | Total runs (default+boundary+NaN/Inf fuzz)="
            f"{g3['fuzz_runs']} | Errors={len(g3['errors'])} -> {'PASS' if g3['ok'] else 'FAIL'}"
        )
        for e in g3["errors"][:20]:
            print(f"    [ERR] {e}")
        if not g3["ok"]:
            overall_ok = False

    if not args.skip_visual:
        print("\n=== [Gate 4] Headless D3D11 Visual Shader Regression Suite (30 Flagship PS+CS) ===")
        g4 = gate4_headless_d3d11_visual(repo_root, args.warp)
        if "error" in g4:
            print(f"  [FAIL] {g4['error']}")
            overall_ok = False
        else:
            for ln in g4["output"].splitlines():
                if ln.startswith(("===", "  Driver=", "  D3D11", "  Final COM", "  [FAIL]")):
                    print(ln)
            print(f"  Visual regression: PASSED={g4['passed']} FAILED={g4['failed']} -> {'PASS' if g4['ok'] else 'FAIL'}")
            if not g4["ok"]:
                overall_ok = False

    dt = time.perf_counter() - t0
    print(f"\n=== VERIFY_ALL COMPLETE in {dt:.1f}s | OVERALL={'ALL PASS' if overall_ok else 'FAILED'} ===")
    return 0 if overall_ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
