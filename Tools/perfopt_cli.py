#!/usr/bin/env python3
"""
perfopt_cli.py — PerfOpt Layer 4: Static Script/HLSL/PE Auditor, Auto-Optimizer & Scorecard CLI
------------------------------------------------------------------------------------------------
Successor to AviUtl1 patch.aul static_audit.py, engineered for AviUtl2 (x64, LuaJIT 2.1, D3D11 FP16).

Subcommands:
  audit-scripts  <path> [--no-fxc] [--jobs N] [--json out.json] [--severity LEVEL]
  audit-binaries <path> [--json out.json]
  fix            <path> [--dry-run | --apply]
  report         <path> -o <report.md> [--no-fxc] [--jobs N]
"""
from __future__ import annotations

import argparse
import concurrent.futures
import datetime
import difflib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from collections import Counter, defaultdict
from dataclasses import asdict, dataclass, field
from pathlib import Path
from typing import Any

if sys.platform == "win32":
    try:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass

SCRIPT_EXTS = {".anm2", ".obj2", ".cam2", ".scn2", ".tra2", ".lua"}
DISCOVERABLE_SCRIPT_EXTS = {".anm2", ".obj2", ".cam2", ".scn2", ".tra2"}
BINARY_EXTS = {".mod2", ".aux2", ".auf2", ".aui2", ".auo2"}

SEVERITY_RANK = {"INFO": 0, "LOW": 1, "MEDIUM": 2, "HIGH": 3, "CRITICAL": 4}

LIFECYCLE_EXPORTS = {
    "RequiredVersion",
    "InitializeLogger",
    "InitializeConfig",
    "InitializeCache",
    "InitializePlugin",
    "UninitializePlugin",
}

EXPECTED_PRIMARY_EXPORTS = {
    ".aui2": {"GetInputPluginTable"},
    ".auo2": {"GetOutputPluginTable"},
    ".auf2": {"GetFilterPluginTable"},
    ".aux2": {"RegisterPlugin", "GetCommonPluginTable"},
    ".mod2": {"GetScriptModuleTable"},
}

WIN_SYSTEM_DLLS = {
    "kernel32.dll", "user32.dll", "gdi32.dll", "advapi32.dll", "shell32.dll",
    "ole32.dll", "oleaut32.dll", "comdlg32.dll", "comctl32.dll", "shlwapi.dll",
    "imm32.dll", "dwmapi.dll", "winmm.dll", "version.dll", "ws2_32.dll",
    "d3d11.dll", "dxgi.dll", "d2d1.dll", "dwrite.dll", "d3dcompiler_47.dll",
    "msvfw32.dll", "msacm32.dll", "propsys.dll", "powrprof.dll", "uxtheme.dll",
    "crypt32.dll", "bcrypt.dll", "bcryptprimitives.dll", "ntdll.dll",
    "rpcrt4.dll", "secur32.dll", "dbghelp.dll", "psapi.dll", "setupapi.dll",
    "windowscodecs.dll", "mfplat.dll", "mfreadwrite.dll", "mfuuid.dll",
    "winhttp.dll", "wininet.dll", "gdiplus.dll", "opengl32.dll",
}

DYNAMIC_CRT_DLLS = {
    "vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll", "msvcp140_1.dll",
    "concrt140.dll", "vcomp140.dll", "ucrtbase.dll", "msvcrt.dll",
}

@dataclass
class Finding:
    file: str
    line: int
    rule: str
    severity: str
    category: str
    message: str
    suggestion: str = ""

@dataclass
class ShaderCheckResult:
    file: str
    line: int
    kind: str
    entry: str
    compiled: bool | None = None
    error_msg: str = ""
    warnings: list[str] = field(default_factory=list)

@dataclass
class BinaryAuditResult:
    file: str
    size_bytes: int
    ext: str
    is_x64: bool = False
    aslr: bool = False
    high_entropy_va: bool = False
    dep: bool = False
    cfg: bool = False
    cet_compat: bool = False
    static_crt: bool = True
    dynamic_crt_dlls: list[str] = field(default_factory=list)
    non_system_dlls: list[str] = field(default_factory=list)
    iat_dlls: list[str] = field(default_factory=list)
    exports_count: int = 0
    primary_exports: list[str] = field(default_factory=list)
    missing_primary: bool = False
    lifecycle_exports: list[str] = field(default_factory=list)
    missing_lifecycle: list[str] = field(default_factory=list)
    vzeroupper_count: int = 0
    vex256_count: int = 0
    has_cpuid: bool = False
    has_xgetbv: bool = False
    avx2_status: str = "CLEAN_SSE2"
    dxbc_count: int = 0
    issues: list[str] = field(default_factory=list)
    warnings: list[str] = field(default_factory=list)

def find_fxc() -> str | None:
    env_fxc = os.environ.get("FXC_EXE")
    if env_fxc and Path(env_fxc).is_file():
        return env_fxc
    which = shutil.which("fxc.exe") or shutil.which("fxc")
    if which:
        return which
    kits_root = Path(r"C:\Program Files (x86)\Windows Kits\10\bin")
    if kits_root.is_dir():
        candidates = sorted(kits_root.glob("10.*/x64/fxc.exe"), reverse=True)
        if candidates:
            return str(candidates[0])
        alt = kits_root / "x64" / "fxc.exe"
        if alt.is_file():
            return str(alt)
    return None

SHADER_BLOCK_RE = re.compile(
    r"--\[(=*)\[(pixelshader|computeshader)@([A-Za-z0-9_]+):?\s*\r?\n(.*?)\]\1\]",
    re.DOTALL,
)

LUA_MASK_RE = re.compile(
    r"--\[(=*)\[.*?\]\1\]"
    r"|--[^\r\n]*"
    r"|\[(=*)\[.*?\]\2\]"
    r'|"(?:\\.|[^"\\\r\n])*"'
    r"|'(?:\\.|[^'\\\r\n])*'",
    re.DOTALL,
)

def mask_lua_non_code(text: str) -> str:
    """Replace comments and string contents with spaces while preserving newlines & quotes."""
    def _repl(m: re.Match[str]) -> str:
        s = m.group(0)
        if s.startswith("--"):
            return re.sub(r"[^\n]", " ", s)
        if s.startswith(('"', "'")):
            inner = re.sub(r"[^\n]", " ", s[1:-1])
            return s[0] + inner + s[-1]
        return re.sub(r"[^\n]", " ", s)
    return LUA_MASK_RE.sub(_repl, text)

def mask_lua_comments_only(text: str) -> str:
    """Replace comments (including --[[...]] shader blocks) with spaces, keeping string literals intact."""
    comment_re = re.compile(
        r"--\[(=*)\[.*?\]\1\]"
        r"|--[^\r\n]*"
        r'|"(?:\\.|[^"\\\r\n])*"'
        r"|'(?:\\.|[^'\\\r\n])*'",
        re.DOTALL,
    )
    def _repl(m: re.Match[str]) -> str:
        s = m.group(0)
        if s.startswith("--"):
            return re.sub(r"[^\n]", " ", s)
        return s
    return comment_re.sub(_repl, text)

def mask_hlsl_comments(hlsl: str) -> str:
    re_c = re.compile(r"//[^\r\n]*|/\*.*?\*/", re.DOTALL)
    return re_c.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), hlsl)

BLOCK_TOKEN_RE = re.compile(r"\b(?:for|while|repeat|until|function|if|do|end)\b")
CLOSURE_RE = re.compile(r"\bfunction\s*\(")
NEXT_RE = re.compile(r"\bnext\s*\(")
TABLE_INS_MID_RE = re.compile(r"\btable\.insert\s*\([^,)]+,[^,)]+,[^)]+\)")
TABLE_REM_MID_RE = re.compile(r"\btable\.remove\s*\([^,)]+,[^)]+\)")
BIT_CGLOBAL_RE = re.compile(r"\b(?:AND|OR|XOR|SHIFT)\s*\(")
DRAWPOLY_CALL_RE = re.compile(r"\bobj\.drawpoly\s*\(([^)]*)\)")
PERPIXEL_RE = re.compile(r"\bobj\.(getpixel|putpixel|copypixel)\s*\(")
PIXELDATA_RE = re.compile(r"\bobj\.(getpixeldata|putpixeldata)\s*\(")
SELF_ALIAS_PS_RE = re.compile(
    r'\bobj\.pixelshader\s*\([^,]+,\s*["\']object["\']\s*,\s*["\']object["\']'
)
MATH_GLOBAL_RE = re.compile(
    r"\bmath\.(?:sin|cos|tan|asin|acos|atan2|sqrt|abs|floor|ceil|exp|log|fmod)\s*\("
)
MATH_POW_OPT_RE = re.compile(r"\bmath\.pow\s*\([^,]+,\s*(?:2(?:\.0)?|3(?:\.0)?|0\.5)\s*\)")
NAN_BOUNDS_RE = re.compile(
    r"\bif\s+([A-Za-z_]\w*)\s*<\s*0(?:\.0)?\s+or\s+\1\s*>=\s*[A-Za-z_0-9.]+"
)
NAN_MINMAX_DIV_RE = re.compile(r"\bmath\.(?:min|max)\s*\([^)]*/[^)]*\)")
SANDBOX_RE = re.compile(r"(?:\b(?:os|debug)\.[A-Za-z_]\w*|\bffi\.C\b)")

def compute_loop_depths(masked_lines: list[str]) -> list[int]:
    """Track per-line Lua loop nesting depth accurately across for/while/repeat/if/function/do/end."""
    depths: list[int] = []
    stack: list[str] = []
    pending_loop_do: int = 0
    for line in masked_lines:
        cur_loop_depth = sum(1 for k in stack if k in ("loop", "repeat"))
        peak_loop_depth = cur_loop_depth

        tokens = BLOCK_TOKEN_RE.findall(line)
        for tok in tokens:
            if tok in ("for", "while"):
                stack.append("loop")
                pending_loop_do += 1
                cur_loop_depth += 1
                if cur_loop_depth > peak_loop_depth:
                    peak_loop_depth = cur_loop_depth
            elif tok == "repeat":
                stack.append("repeat")
                cur_loop_depth += 1
                if cur_loop_depth > peak_loop_depth:
                    peak_loop_depth = cur_loop_depth
            elif tok == "until":
                for j in range(len(stack) - 1, -1, -1):
                    if stack[j] == "repeat":
                        stack.pop(j)
                        cur_loop_depth = max(0, cur_loop_depth - 1)
                        break
            elif tok in ("if", "function"):
                stack.append("block")
            elif tok == "do":
                if pending_loop_do > 0:
                    pending_loop_do -= 1
                else:
                    stack.append("block")
            elif tok == "end":
                if stack:
                    popped = stack.pop()
                    if popped in ("loop", "repeat"):
                        cur_loop_depth = max(0, cur_loop_depth - 1)
                        if popped == "loop" and pending_loop_do > 0:
                            pending_loop_do -= 1
        depths.append(peak_loop_depth)
    return depths

# HLSL Static & Real fxc.exe (0x00048800) Audit
HLSL_INT_VAR_RE = re.compile(r"\bint(?:[234])?\s+([A-Za-z_]\w*)")
HLSL_POW_RE = re.compile(r"\bpow\s*\(([^,]+),")
HLSL_NORM_RE = re.compile(r"\bnormalize\s*\(([^)]+)\)")
HLSL_SANITIZE_RE = re.compile(r"\b(?:isfinite|isnan|isinf|safe_f|sanitize|asuint)\b")

def audit_hlsl_static(
    rel_file: str, base_line: int, kind: str, entry: str, hlsl: str
) -> list[Finding]:
    findings: list[Finding] = []
    clean = mask_hlsl_comments(hlsl)
    lines = clean.splitlines()

    # Track signed int variables for X3556 signed int div/mod detection
    int_vars: set[str] = set()
    for ln in lines:
        for m in HLSL_INT_VAR_RE.finditer(ln):
            int_vars.add(m.group(1))

    has_sanitizer = bool(HLSL_SANITIZE_RE.search(clean))
    has_pow_warn = False
    has_norm_warn = False

    def _is_float_or_uint_token(tok: str) -> bool:
        t = tok.strip()
        if t.startswith(("float(", "(float)", "uint(", "(uint)")):
            return True
        if re.match(r"^\d+\.\d*f?$|^\.\d+f?$|^\d+f$|^\d+u$", t, re.IGNORECASE):
            return True
        return False

    for idx, ln in enumerate(lines):
        lno = base_line + idx + 1

        # HL001: Signed int division/modulo on EITHER LHS or RHS (fxc X3556 => fatal under 0x00048800!)
        if int_vars and ("/" in ln or "%" in ln):
            seen_iv_on_line: set[str] = set()
            for iv in sorted(int_vars):
                if iv in seen_iv_on_line:
                    continue
                # LHS: iv / rhs  or  iv % rhs
                m_lhs = re.search(rf"(?<!\))\b{re.escape(iv)}\s*([/%])\s*([A-Za-z0-9_.(]+)", ln)
                if m_lhs:
                    prefix = ln[:m_lhs.start()].rstrip()
                    op = m_lhs.group(1)
                    rhs = m_lhs.group(2)
                    cast_safe = prefix.endswith(("(float)", "float(", "(uint)", "uint("))
                    rhs_safe = (op == "/" and _is_float_or_uint_token(rhs))
                    if not cast_safe and not rhs_safe:
                        findings.append(Finding(
                            file=rel_file, line=lno, rule="HL001", severity="HIGH",
                            category="HLSL_STRICT",
                            message=f"[{kind}@{entry}] Signed int '{iv}' used in '{op}' (triggers fxc X3556 -> fatal under AviUtl2 0x00048800)",
                            suggestion="Cast operands to uint or float arithmetic.",
                        ))
                        seen_iv_on_line.add(iv)
                        continue
                # RHS: lhs / iv  or  lhs % iv
                m_rhs = re.search(rf"([A-Za-z0-9_.]+|\))\s*([/%])\s*(?:\(\s*)?\b{re.escape(iv)}\b", ln)
                if m_rhs:
                    lhs = m_rhs.group(1)
                    op = m_rhs.group(2)
                    between = ln[m_rhs.start(2) + 1 : m_rhs.end()].rstrip()
                    cast_safe = bool(re.search(r"(?:\((?:float|uint)\)|(?:float|uint)\()\s*" + re.escape(iv) + r"\b", between))
                    lhs_safe = (op == "/" and _is_float_or_uint_token(lhs))
                    if op == "/" and lhs == ")":
                        # Check if the closed paren was a float(...) or (float)... cast
                        pre_lhs = ln[:m_rhs.start(1)].rstrip()
                        if re.search(r"(?:float|uint)\s*\([^()]*$", pre_lhs):
                            lhs_safe = True
                    if not cast_safe and not lhs_safe:
                        findings.append(Finding(
                            file=rel_file, line=lno, rule="HL001", severity="HIGH",
                            category="HLSL_STRICT",
                            message=f"[{kind}@{entry}] Signed int '{iv}' used as RHS of '{op}' (triggers fxc X3556 -> fatal under AviUtl2 0x00048800)",
                            suggestion="Cast operands to uint or float arithmetic.",
                        ))
                        seen_iv_on_line.add(iv)

        # HL002a: Unprotected pow(x, y) where x may be negative (causes FP16 NaN!)
        if not has_pow_warn:
            for pm in HLSL_POW_RE.finditer(ln):
                arg0 = pm.group(1).strip()
                if not re.search(r"\b(?:max|abs|saturate|clamp)\s*\(", arg0) and not re.match(r"^[0-9.]+f?$", arg0):
                    findings.append(Finding(
                        file=rel_file, line=lno, rule="HL002", severity="MEDIUM",
                        category="HLSL_FP16_NAN",
                        message=f"[{kind}@{entry}] Unprotected pow({arg0}, ...) risks FP16 NaN if base < 0",
                        suggestion="Wrap base with max(x, 1e-6f) or abs(x).",
                    ))
                    has_pow_warn = True
                    break

        if not has_norm_warn:
            for nm in HLSL_NORM_RE.finditer(ln):
                arg0 = nm.group(1).strip()
                if "1e-" not in ln and "0.000" not in ln and "length" not in ln:
                    findings.append(Finding(
                        file=rel_file, line=lno, rule="HL002", severity="LOW",
                        category="HLSL_FP16_NAN",
                        message=f"[{kind}@{entry}] normalize({arg0}) without visible zero-length guard risks FP16 NaN",
                        suggestion="Guard with length > 1e-6f or add tiny epsilon vector.",
                    ))
                    has_norm_warn = True
                    break

    # HL002c: Missing FP16 NaN/Inf output sanitizer on shader
    if not has_sanitizer and ("SV_Target" in clean or "RWTexture2D" in clean):
        findings.append(Finding(
            file=rel_file, line=base_line, rule="HL002", severity="INFO",
            category="HLSL_FP16_NAN",
            message=f"[{kind}@{entry}] Shader lacks explicit FP16 NaN/Inf sanitizer (asuint 0x7F800000 / isfinite)",
            suggestion="Add safe_f() using (asuint(x) & 0x7F800000u) == 0x7F800000u before returning FP16 output.",
        ))

    return findings

def compile_hlsl_fxc(
    fxc_path: str, task: tuple[str, int, str, str, str]
) -> ShaderCheckResult:
    rel_file, line, kind, entry, hlsl = task
    profile = "ps_5_0" if kind == "pixelshader" else "cs_5_0"
    res = ShaderCheckResult(file=rel_file, line=line, kind=kind, entry=entry)
    with tempfile.TemporaryDirectory(prefix="sopt_fxc_") as td:
        sf = Path(td) / f"{entry}.hlsl"
        sf.write_text(hlsl, encoding="utf-8")
        try:
            proc = subprocess.run(
                [fxc_path, "/nologo", "/T", profile, "/E", entry, "/WX", "/Ges", "/O3", "/Fo", os.devnull, str(sf)],
                capture_output=True, text=True, timeout=20,
            )
            if proc.returncode == 0:
                res.compiled = True
            else:
                res.compiled = False
                lines = [l.strip() for l in (proc.stderr or proc.stdout).splitlines() if l.strip()]
                res.error_msg = " | ".join(lines[:3])
        except Exception as exc:
            res.compiled = False
            res.error_msg = f"fxc execution error: {exc}"
    return res

def audit_single_script(
    fp: Path, root: Path, script_root: Path | None
) -> tuple[list[Finding], list[tuple[str, int, str, str, str]], dict[str, int]]:
    findings: list[Finding] = []
    shader_tasks: list[tuple[str, int, str, str, str]] = []
    stats = Counter()
    rel = fp.relative_to(root).as_posix() if fp != root else fp.name
    ext = fp.suffix.lower()

    if script_root is not None and ext in DISCOVERABLE_SCRIPT_EXTS:
        try:
            srel = fp.relative_to(script_root)
            if len(srel.parts) > 2:
                findings.append(Finding(
                    file=rel, line=1, rule="DISC01", severity="HIGH",
                    category="DISCOVERY",
                    message=f"Script nested {len(srel.parts)-1} folders deep under Script/ ({srel.as_posix()}); AviUtl2 only discovers <=1 subfolder level!",
                    suggestion="Move script into Script/ or Script/<Folder>/ (max 1 level deep).",
                ))
        except ValueError:
            pass

    raw = fp.read_bytes()
    if raw.startswith(b"\xef\xbb\xbf"):
        findings.append(Finding(
            file=rel, line=1, rule="ENC02", severity="MEDIUM",
            category="ENCODING",
            message="File has UTF-8 BOM (AviUtl2 Script2 expects UTF-8 without BOM)",
            suggestion="Strip UTF-8 BOM via `perfopt_cli.py fix --apply`.",
        ))
        stats["bom_files"] += 1

    try:
        text = raw.decode("utf-8-sig")
    except UnicodeDecodeError as e:
        findings.append(Finding(
            file=rel, line=1, rule="ENC01", severity="HIGH",
            category="ENCODING",
            message=f"Invalid UTF-8 encoding ({e}); AviUtl2 Script2 requires UTF-8",
            suggestion="Convert file from Shift-JIS/CP932 to UTF-8 without BOM.",
        ))
        return findings, shader_tasks, dict(stats)

    for sm in SHADER_BLOCK_RE.finditer(text):
        kind, entry, hlsl = sm.group(2), sm.group(3), sm.group(4)
        lno = text.count("\n", 0, sm.start()) + 1
        stats["shaders"] += 1
        shader_tasks.append((rel, lno, kind, entry, hlsl))
        findings.extend(audit_hlsl_static(rel, lno, kind, entry, hlsl))

    no_comments = mask_lua_comments_only(text)
    masked = mask_lua_non_code(text)
    code_lines = no_comments.splitlines()
    masked_lines = masked.splitlines()
    depths = compute_loop_depths(masked_lines)

    file_rule_counts: Counter[str] = Counter()

    for idx, (cline, mline) in enumerate(zip(code_lines, masked_lines)):
        lno = idx + 1
        loop_d = depths[idx]
        if not mline.strip():
            continue

        if SANDBOX_RE.search(mline):
            findings.append(Finding(
                file=rel, line=lno, rule="SBX01", severity="CRITICAL",
                category="SANDBOX",
                message="References AviUtl2 sandbox-stripped os.*, debug.*, or ffi.C",
                suggestion="Remove os/debug/ffi.C or delegate native work to a .mod2 module.",
            ))

        if loop_d > 0 and CLOSURE_RE.search(mline):
            findings.append(Finding(
                file=rel, line=lno, rule="LJ001", severity="HIGH",
                category="LUAJIT_ABORT",
                message=f"Anonymous closure `function(...)` inside loop (depth={loop_d}) triggers LuaJIT BC_FNEW hard trace abort!",
                suggestion="Hoist function definition outside the loop and pass explicit state.",
            ))

        if NEXT_RE.search(mline):
            sev = "HIGH" if loop_d > 0 else "MEDIUM"
            findings.append(Finding(
                file=rel, line=lno, rule="LJ002", severity=sev,
                category="LUAJIT_ABORT",
                message="Raw `next()` call aborts LuaJIT trace compilation",
                suggestion="Use dense array `for i=1,n` iteration or pre-cached key array.",
            ))
        if loop_d > 0 and (TABLE_INS_MID_RE.search(mline) or TABLE_REM_MID_RE.search(mline)):
            findings.append(Finding(
                file=rel, line=lno, rule="LJ002", severity="HIGH",
                category="LUAJIT_ABORT",
                message="Mid-array `table.insert(t,pos,v)` or `table.remove(t,pos)` inside loop aborts/stitches trace + O(N) shift",
                suggestion="Use swap-remove (`t[i]=t[n]; t[n]=nil`) or `opt.soa_vec3` / ring buffer.",
            ))

        if loop_d > 0 and BIT_CGLOBAL_RE.search(mline):
            if file_rule_counts["LJ003"] < 3:
                findings.append(Finding(
                    file=rel, line=lno, rule="LJ003", severity="MEDIUM",
                    category="LUAJIT_STITCH",
                    message="AviUtl2 C-global bitwise AND/OR/XOR/SHIFT inside loop causes trace stitch on every call",
                    suggestion="Use JIT-inlined `opt.band`/`opt.bor`/`opt.bxor`/`opt.shift` (or `bit.*`).",
                ))
            file_rule_counts["LJ003"] += 1

        if loop_d > 0:
            dm = DRAWPOLY_CALL_RE.search(mline)
            if dm:
                args_str = dm.group(1)
                if args_str.count(",") >= 10:
                    if file_rule_counts["LJ004"] < 3:
                        findings.append(Finding(
                            file=rel, line=lno, rule="LJ004", severity="HIGH",
                            category="LUAJIT_STITCH",
                            message="Scalar `obj.drawpoly(...)` inside loop pays per-quad trace stitch + D3D11 draw call",
                            suggestion="Batch quads with `opt.poly_batch()` -> single `obj.drawpoly(verts, 3)` (5x-30x faster).",
                        ))
                    file_rule_counts["LJ004"] += 1

        pm = PERPIXEL_RE.search(mline)
        if pm and loop_d > 0:
            fn_name = pm.group(1)
            sev = "CRITICAL" if fn_name in ("putpixel", "copypixel") else "HIGH"
            if file_rule_counts["GPU01"] < 3:
                findings.append(Finding(
                    file=rel, line=lno, rule="GPU01", severity=sev,
                    category="GPU_STALL",
                    message=f"`obj.{fn_name}()` inside loop (depth={loop_d}) dispatches per-pixel CS / cache churn!",
                    suggestion="Rewrite pixel loop as embedded `--[[pixelshader@...]]` or `PerfOpt::Dispatch`.",
                ))
            file_rule_counts["GPU01"] += 1

        pdm = PIXELDATA_RE.search(mline)
        if pdm:
            if file_rule_counts["GPU02"] < 2:
                findings.append(Finding(
                    file=rel, line=lno, rule="GPU02", severity="HIGH",
                    category="GPU_READBACK",
                    message=f"`obj.{pdm.group(1)}()` triggers full VRAM<->RAM PCIe staging transfer (4.5-9 ms @ 1080p-4K)",
                    suggestion="Offload to embedded HLSL shader or `opt.gpu_fast()` (`PerfOpt::Dispatch`).",
                ))
            file_rule_counts["GPU02"] += 1

        if loop_d > 0 and SELF_ALIAS_PS_RE.search(cline):
            if file_rule_counts["GPU03"] < 2:
                findings.append(Finding(
                    file=rel, line=lno, rule="GPU03", severity="MEDIUM",
                    category="GPU_CLONE",
                    message='Self-aliasing `obj.pixelshader(..., "object", "object")` inside loop forces implicit GPU texture clone',
                    suggestion="Use `opt.shader_pack.pingpong()` to alternate scratch buffers.",
                ))
            file_rule_counts["GPU03"] += 1

        if loop_d > 0 and MATH_GLOBAL_RE.search(mline):
            file_rule_counts["GC001"] += 1
            if file_rule_counts["GC001"] == 2:
                findings.append(Finding(
                    file=rel, line=lno, rule="GC001", severity="LOW",
                    category="LUAJIT_HOIST",
                    message="Repeated global `math.*` table lookups inside loop",
                    suggestion="Hoist `local sin, cos, sqrt = math.sin, math.cos, math.sqrt` above the loop.",
                ))

        if MATH_POW_OPT_RE.search(mline):
            if file_rule_counts["GC002"] < 2:
                findings.append(Finding(
                    file=rel, line=lno, rule="GC002", severity="LOW",
                    category="LUAJIT_MATH",
                    message="`math.pow(x, 2/3/0.5)` is slower than direct multiply or `math.sqrt`",
                    suggestion="Replace with `x * x`, `x * x * x`, or `math.sqrt(x)` (`perfopt_cli.py fix`).",
                ))
            file_rule_counts["GC002"] += 1

        if NAN_BOUNDS_RE.search(mline):
            if file_rule_counts["NAN01"] < 3:
                findings.append(Finding(
                    file=rel, line=lno, rule="NAN01", severity="MEDIUM",
                    category="LUAJIT_NAN",
                    message="Non-negated bounds check `x < 0 or x >= w` evaluates FALSE for NaN, bypassing the guard!",
                    suggestion="Use NaN-safe `if not (x >= 0 and x < w)` or `opt.math_fast.in_bounds(x, y, w, h)`.",
                ))
            file_rule_counts["NAN01"] += 1

        if NAN_MINMAX_DIV_RE.search(mline):
            if file_rule_counts["NAN02"] < 2:
                findings.append(Finding(
                    file=rel, line=lno, rule="NAN02", severity="LOW",
                    category="LUAJIT_NAN",
                    message="`math.min/max` with division risks LuaJIT SSE minsd/maxsd NaN propagation (differs from Lua 5.1)",
                    suggestion="Use `opt.math_fast.min_safe` / `max_safe` or `clamp_safe`.",
                ))
            file_rule_counts["NAN02"] += 1

    return findings, shader_tasks, dict(stats)

def run_audit_scripts(
    target: Path, use_fxc: bool = True, jobs: int = 8
) -> tuple[list[Path], list[Finding], list[ShaderCheckResult], dict[str, Any]]:
    if target.is_file():
        files = [target]
        root = target.parent
    else:
        root = target
        files = sorted(
            p for p in target.rglob("*")
            if p.is_file() and p.suffix.lower() in SCRIPT_EXTS
        )

    script_root: Path | None = None
    if root.name.lower() == "script":
        script_root = root
    elif (root / "Script").is_dir():
        script_root = root / "Script"

    all_findings: list[Finding] = []
    all_shader_tasks: list[tuple[str, int, str, str, str]] = []
    totals: Counter[str] = Counter()

    for fp in files:
        f_list, s_tasks, st = audit_single_script(fp, root, script_root)
        all_findings.extend(f_list)
        all_shader_tasks.extend(s_tasks)
        totals.update(st)

    fxc_path = find_fxc() if use_fxc else None
    shader_results: list[ShaderCheckResult] = []
    if fxc_path and all_shader_tasks:
        max_workers = max(1, min(jobs, len(all_shader_tasks)))
        with concurrent.futures.ThreadPoolExecutor(max_workers=max_workers) as pool:
            shader_results = list(pool.map(lambda t: compile_hlsl_fxc(fxc_path, t), all_shader_tasks))
        for sr in shader_results:
            if sr.compiled is False:
                all_findings.append(Finding(
                    file=sr.file, line=sr.line, rule="HL003", severity="CRITICAL",
                    category="HLSL_FXC",
                    message=f"[{sr.kind}@{sr.entry}] fxc /WX /Ges /O3 (0x00048800) FAILED: {sr.error_msg}",
                    suggestion="Fix all HLSL compiler errors and warnings before shipping to AviUtl2.",
                ))

    meta = {
        "files_scanned": len(files),
        "shaders_found": len(all_shader_tasks),
        "fxc_used": bool(fxc_path and all_shader_tasks),
        "fxc_path": fxc_path or "",
        "fxc_passed": sum(1 for r in shader_results if r.compiled is True),
        "fxc_failed": sum(1 for r in shader_results if r.compiled is False),
        "bom_files": totals.get("bom_files", 0),
    }
    return files, all_findings, shader_results, meta

# Binary PE64 + Mitigations (ASLR/HEVA/DEP/CFG/CET) + AVX2 VEX Isolation Audit
def scan_text_isa(text_bytes: bytes) -> tuple[int, int, bool, bool]:
    """
    Scan executable .text bytes for:
      - vzeroupper (C5 F8 77)
      - 256-bit VEX prefixes (C5 [L=1] and C4 [L=1]) heuristic (conservative on x64 code)
      - cpuid (0F A2) and xgetbv (0F 01 D0) runtime ISA detection instructions
    """
    vzeroupper = text_bytes.count(b"\xc5\xf8\x77")
    has_cpuid  = (b"\x0f\xa2" in text_bytes)
    has_xgetbv = (b"\x0f\x01\xd0" in text_bytes)

    # 2-byte VEX: 0xC5, byte1 has bit2 (L=1, 256-bit) and bit7..3 valid
    # 3-byte VEX: 0xC4, map in {1,2,3}, byte2 has bit2 (L=1)
    # Note: raw byte scan can overcount inside data/immediates, so pair with vzeroupper!
    vex256 = 0
    mv = memoryview(text_bytes)
    n = len(mv)
    i = 0
    while i + 3 < n:
        b0 = mv[i]
        if b0 == 0xC5:
            b1 = mv[i + 1]
            if b1 == 0xF8 and mv[i + 2] == 0x77:
                i += 3
                continue
            # 2-byte VEX with L=1 (0x04) and common AVX opcodes (vmov/vadd/vmul/vpxor/etc.)
            if (b1 & 0x04) and mv[i + 2] in (0x10, 0x11, 0x28, 0x29, 0x58, 0x59, 0x5C, 0x5E, 0x6F, 0x7F, 0xEF):
                vex256 += 1
                i += 3
                continue
        elif b0 == 0xC4:
            b1 = mv[i + 1]
            b2 = mv[i + 2]
            map_sel = b1 & 0x1F
            if map_sel in (1, 2, 3) and (b2 & 0x04):
                vex256 += 1
                i += 4
                continue
        i += 1
    return vzeroupper, vex256, has_cpuid, has_xgetbv

def count_embedded_dxbc(raw: bytes) -> int:
    valid = 0
    for m in re.finditer(rb"DXBC", raw):
        off = m.start()
        if off + 32 <= len(raw):
            ver_maj, ver_min = struct.unpack_from("<HH", raw, off + 20)
            sz = struct.unpack_from("<I", raw, off + 24)[0]
            if ver_maj == 1 and ver_min == 0 and 64 <= sz <= 2 * 1024 * 1024 and off + sz <= len(raw):
                valid += 1
    return valid

def audit_single_binary(fp: Path, root: Path) -> BinaryAuditResult:
    rel = fp.relative_to(root).as_posix() if fp != root else fp.name
    raw = fp.read_bytes()
    res = BinaryAuditResult(file=rel, size_bytes=len(raw), ext=fp.suffix.lower())
    res.dxbc_count = count_embedded_dxbc(raw)

    try:
        import pefile
    except ImportError:
        res.issues.append("pefile Python package not installed; install via `pip install pefile`")
        return res

    try:
        pe = pefile.PE(data=raw)
    except Exception as exc:
        res.issues.append(f"Invalid PE binary: {exc}")
        return res

    try:
        res.is_x64 = (pe.FILE_HEADER.Machine == 0x8664 and pe.OPTIONAL_HEADER.Magic == 0x20B)
        if not res.is_x64:
            res.issues.append(f"Non-x64 PE32+ binary (Machine=0x{pe.FILE_HEADER.Machine:04X})")

        dc = pe.OPTIONAL_HEADER.DllCharacteristics
        res.high_entropy_va = bool(dc & 0x0020)
        res.aslr            = bool(dc & 0x0040)
        res.dep             = bool(dc & 0x0100)
        res.cfg             = bool(dc & 0x4000)

        if hasattr(pe, "DIRECTORY_ENTRY_DEBUG"):
            for dbg in pe.DIRECTORY_ENTRY_DEBUG:
                if dbg.struct.Type == 20:
                    ex_val = 0
                    ptr = dbg.struct.PointerToRawData
                    if ptr and ptr + 4 <= len(raw):
                        ex_val = struct.unpack_from("<I", raw, ptr)[0]
                    elif dbg.struct.AddressOfRawData:
                        try:
                            dbg_bytes = pe.get_data(dbg.struct.AddressOfRawData, 4)
                            if dbg_bytes and len(dbg_bytes) >= 4:
                                ex_val = struct.unpack_from("<I", dbg_bytes)[0]
                        except Exception:
                            pass
                    if ex_val & 0x0001:
                        res.cet_compat = True

        if not res.aslr:
            res.issues.append("Missing ASLR (/DYNAMICBASE)")
        if not res.high_entropy_va:
            res.issues.append("Missing HighEntropyVA (/HIGHENTROPYVA)")
        if not res.dep:
            res.issues.append("Missing DEP (/NXCOMPAT)")
        if not res.cfg:
            res.issues.append("Missing Control Flow Guard (/guard:cf)")
        if not res.cet_compat:
            res.issues.append("Missing Intel CET Shadow Stack compatibility (/CETCOMPAT)")

        if hasattr(pe, "DIRECTORY_ENTRY_IMPORT"):
            for entry in pe.DIRECTORY_ENTRY_IMPORT:
                dll = entry.dll.decode("ascii", "ignore")
                low = dll.lower()
                res.iat_dlls.append(dll)
                if low in DYNAMIC_CRT_DLLS:
                    res.static_crt = False
                    res.dynamic_crt_dlls.append(dll)
                elif low not in WIN_SYSTEM_DLLS and not low.startswith("api-ms-win-") and not low.startswith("ext-ms-"):
                    res.non_system_dlls.append(dll)

        if not res.static_crt:
            res.warnings.append(f"Dynamic CRT dependency detected ({res.dynamic_crt_dlls}); prefer static /MT")
        if res.non_system_dlls:
            res.issues.append(f"Non-system IAT DLL dependencies: {res.non_system_dlls}")

        exports: set[str] = set()
        if hasattr(pe, "DIRECTORY_ENTRY_EXPORT") and pe.DIRECTORY_ENTRY_EXPORT:
            for sym in pe.DIRECTORY_ENTRY_EXPORT.symbols:
                if sym.name:
                    exports.add(sym.name.decode("utf-8", "replace"))
        res.exports_count = len(exports)
        expected_prim = EXPECTED_PRIMARY_EXPORTS.get(res.ext, set())
        res.primary_exports = sorted(exports & expected_prim)
        res.missing_primary = bool(expected_prim and not res.primary_exports)
        res.lifecycle_exports = sorted(exports & LIFECYCLE_EXPORTS)
        res.missing_lifecycle = sorted(LIFECYCLE_EXPORTS - exports)

        if res.missing_primary:
            res.issues.append(f"Missing required {res.ext} primary export: {sorted(expected_prim)}")
        if res.missing_lifecycle:
            res.warnings.append(f"Missing recommended lifecycle exports: {res.missing_lifecycle}")

        # Executable .text AVX2 VEX / CPUID isolation analysis
        text_chunks = []
        for sec in pe.sections:
            # IMAGE_SCN_MEM_EXECUTE = 0x20000000
            if sec.Characteristics & 0x20000000:
                text_chunks.append(sec.get_data())
        text_bytes = b"".join(text_chunks)
    finally:
        pe.close()
    vzu, vex256, has_cpuid, has_xgetbv = scan_text_isa(text_bytes)
    res.vzeroupper_count = vzu
    res.vex256_count = vex256
    res.has_cpuid = has_cpuid
    res.has_xgetbv = has_xgetbv

    # Classify AVX2 safety:
    # MSVC static CRT emits ~2-6 CPUID-gated AVX2 memcpy/memset vzeroupper sites in every x64 binary.
    if vzu <= 6:
        res.avx2_status = "CLEAN_SSE2"
    elif has_cpuid and has_xgetbv:
        res.avx2_status = "CPUID_GUARDED_AVX2"
    else:
        res.avx2_status = "WARN_UNGUARDED_AVX2"
        res.issues.append(
            f"Found {vzu} vzeroupper / {vex256} 256-bit VEX ops without CPUID+XGETBV runtime guard!"
        )

    stem = fp.stem
    ext_tag = res.ext.lstrip(".")
    native_root = root / "NativeSrc" if (root / "NativeSrc").is_dir() else (
        root.parent / "NativeSrc" if (root.parent / "NativeSrc").is_dir() else None
    )
    if native_root:
        exact_ext = f"{stem}_{ext_tag}".lower()
        exact_stem = stem.lower()
        proj_dirs = [d for d in native_root.iterdir() if d.is_dir() and d.name.lower() == exact_ext]
        if not proj_dirs:
            proj_dirs = [d for d in native_root.iterdir() if d.is_dir() and d.name.lower() == exact_stem]
        for pd in proj_dirs:
            build_bats = list(pd.glob("build*.bat"))
            avx2_tus = [f for f in pd.rglob("*avx2*.cpp")]
            for bat in build_bats:
                btxt = bat.read_text(encoding="utf-8", errors="replace")
                if "/arch:AVX2" in btxt and not avx2_tus:
                    res.avx2_status = "WARN_GLOBAL_AVX2_TU"
                    res.warnings.append(
                        f"{bat.relative_to(native_root).as_posix()} passes global /arch:AVX2 without a dedicated *avx2*.cpp TU split"
                    )
                elif avx2_tus and vzu > 6:
                    res.avx2_status = "ISOLATED_TU_AVX2"

    return res

def run_audit_binaries(target: Path) -> list[BinaryAuditResult]:
    if target.is_file():
        return [audit_single_binary(target, target.parent)]
    bins = sorted(
        p for p in target.rglob("*")
        if p.is_file() and p.suffix.lower() in BINARY_EXTS
    )
    return [audit_single_binary(b, target) for b in bins]

SAFE_POW2_RE = re.compile(r"\bmath\.pow\s*\(\s*([A-Za-z_][A-Za-z0-9_.]*)\s*,\s*2(?:\.0)?\s*\)")
SAFE_POW3_RE = re.compile(r"\bmath\.pow\s*\(\s*([A-Za-z_][A-Za-z0-9_.]*)\s*,\s*3(?:\.0)?\s*\)")
SAFE_POWHALF_RE = re.compile(r"\bmath\.pow\s*\(\s*([A-Za-z_][A-Za-z0-9_.]*)\s*,\s*0\.5\s*\)")
SAFE_NAN_BOUNDS_2D_RE = re.compile(
    r"\bif\s+([A-Za-z_]\w*)\s*<\s*0(?:\.0)?\s+or\s+\1\s*>=\s*([A-Za-z_][A-Za-z0-9_.]*)"
    r"\s+or\s+([A-Za-z_]\w*)\s*<\s*0(?:\.0)?\s+or\s+\3\s*>=\s*([A-Za-z_][A-Za-z0-9_.]*)\s+then\b"
)
SAFE_NAN_BOUNDS_RE = re.compile(
    r"\bif\s+([A-Za-z_]\w*)\s*<\s*0(?:\.0)?\s+or\s+\1\s*>=\s*([A-Za-z_][A-Za-z0-9_.]*)\s+then\b"
)

def _rewrite_code_span(code: str, counts: Counter[str]) -> str:
    new_code, n = SAFE_POW2_RE.subn(r"((\1) * (\1))", code)
    if n:
        counts["math.pow(x,2)->x*x"] += n
        code = new_code
    new_code, n = SAFE_POW3_RE.subn(r"((\1) * (\1) * (\1))", code)
    if n:
        counts["math.pow(x,3)->x*x*x"] += n
        code = new_code
    new_code, n = SAFE_POWHALF_RE.subn(r"math.sqrt(\1)", code)
    if n:
        counts["math.pow(x,0.5)->sqrt"] += n
        code = new_code
    new_code, n = SAFE_NAN_BOUNDS_2D_RE.subn(r"if not (\1 >= 0 and \1 < \2 and \3 >= 0 and \3 < \4) then", code)
    if n:
        counts["nan_safe_bounds_2d"] += n
        code = new_code
    new_code, n = SAFE_NAN_BOUNDS_RE.subn(r"if not (\1 >= 0 and \1 < \2) then", code)
    if n:
        counts["nan_safe_bounds_1d"] += n
        code = new_code
    return code

def rewrite_lua_segment(seg: str) -> tuple[str, Counter[str]]:
    """Tokenize via LUA_MASK_RE so strings, -- comments, --[[...]] and --[=[...]=] blocks are never mutated."""
    counts: Counter[str] = Counter()
    pieces: list[str] = []
    last = 0
    for m in LUA_MASK_RE.finditer(seg):
        if m.start() > last:
            pieces.append(_rewrite_code_span(seg[last:m.start()], counts))
        pieces.append(m.group(0))
        last = m.end()
    if last < len(seg):
        pieces.append(_rewrite_code_span(seg[last:], counts))
    return "".join(pieces), counts

def fix_single_script(fp: Path, apply: bool) -> tuple[bool, Counter[str], str]:
    raw = fp.read_bytes()
    had_bom = raw.startswith(b"\xef\xbb\xbf")
    try:
        orig_text = raw.decode("utf-8-sig")
    except UnicodeDecodeError:
        return False, Counter({"_skip_non_utf8": 1}), ""

    total_counts: Counter[str] = Counter()
    if had_bom:
        total_counts["strip_utf8_bom"] += 1

    pieces: list[str] = []
    last = 0
    for sm in SHADER_BLOCK_RE.finditer(orig_text):
        rewritten, c = rewrite_lua_segment(orig_text[last:sm.start()])
        pieces.append(rewritten)
        pieces.append(sm.group(0))
        total_counts.update(c)
        last = sm.end()
    tail_rewritten, c = rewrite_lua_segment(orig_text[last:])
    pieces.append(tail_rewritten)
    total_counts.update(c)

    new_text = "".join(pieces)
    changed = had_bom or (new_text != orig_text)
    diff_str = ""
    if changed:
        diff_lines = list(difflib.unified_diff(
            orig_text.splitlines(keepends=True),
            new_text.splitlines(keepends=True),
            fromfile=f"a/{fp.name}",
            tofile=f"b/{fp.name}",
            n=2,
        ))
        diff_str = "".join(diff_lines)
        if apply:
            fp.write_bytes(new_text.encode("utf-8"))
    return changed, total_counts, diff_str

def cmd_audit_scripts(args: argparse.Namespace) -> int:
    target = Path(args.path)
    if not target.exists():
        print(f"[ERROR] Path does not exist: {target}", file=sys.stderr)
        return 2

    files, findings, shader_results, meta = run_audit_scripts(
        target, use_fxc=(not args.no_fxc), jobs=args.jobs
    )
    min_sev = SEVERITY_RANK[args.severity.upper()]
    filtered = [f for f in findings if SEVERITY_RANK[f.severity] >= min_sev]

    by_rule = Counter(f.rule for f in filtered)
    by_sev = Counter(f.severity for f in filtered)
    by_file = Counter(f.file for f in filtered)

    print("=" * 78)
    print(f"PerfOpt Layer 4 — Script & HLSL Audit: {target}")
    print("=" * 78)
    print(f"Files Scanned : {meta['files_scanned']} | UTF-8 BOM: {meta['bom_files']}")
    if meta["fxc_used"]:
        print(f"HLSL Shaders  : {meta['shaders_found']} | fxc /WX /Ges /O3 PASS={meta['fxc_passed']} FAIL={meta['fxc_failed']}")
    else:
        print(f"HLSL Shaders  : {meta['shaders_found']} (fxc skipped)")
    print(
        f"Findings (>={args.severity.upper()}): {len(filtered)} "
        f"[CRITICAL={by_sev['CRITICAL']}, HIGH={by_sev['HIGH']}, MEDIUM={by_sev['MEDIUM']}, "
        f"LOW={by_sev['LOW']}, INFO={by_sev['INFO']}]"
    )
    if by_rule:
        print("Rule Summary  :")
        for rule, cnt in by_rule.most_common():
            print(f"  {rule:8s} : {cnt:4d}")

    if by_file:
        print("Top Hotspots  :")
        for fpath, cnt in by_file.most_common(12):
            print(f"  {cnt:4d}  {fpath}")

    if filtered and args.max_findings > 0:
        print(f"\nSample Findings (showing up to {args.max_findings}):")
        ranked = sorted(filtered, key=lambda x: (-SEVERITY_RANK[x.severity], x.file, x.line))
        for f in ranked[: args.max_findings]:
            print(f"  [{f.severity:8s}] {f.rule:6s} {f.file}:{f.line} — {f.message}")

    if args.json:
        payload = {
            "meta": meta,
            "summary_by_severity": dict(by_sev),
            "summary_by_rule": dict(by_rule),
            "findings": [asdict(f) for f in filtered],
        }
        Path(args.json).write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")
        print(f"\nJSON report written to: {args.json}")

    has_critical = (by_sev["CRITICAL"] > 0 or meta["fxc_failed"] > 0)
    return 1 if has_critical else 0

def cmd_audit_binaries(args: argparse.Namespace) -> int:
    target = Path(args.path)
    if not target.exists():
        print(f"[ERROR] Path does not exist: {target}", file=sys.stderr)
        return 2

    results = run_audit_binaries(target)
    print("=" * 108)
    print(f"PerfOpt Layer 4 — Native x64 PE Hardening & AVX2 ISA Audit: {target} ({len(results)} binaries)")
    print("=" * 108)
    hdr = f"{'Binary':32s} {'Size':>9s} {'x64':>3s} {'ASLR':>4s} {'HEVA':>4s} {'DEP':>3s} {'CFG':>3s} {'CET':>3s} {'CRT':>4s} {'VZU':>4s} {'ISA Status':>20s} {'DXBC':>4s}"
    print(hdr)
    print("-" * len(hdr))
    total_issues = 0
    for r in results:
        total_issues += len(r.issues)
        bname = Path(r.file).name
        yn = lambda b: "OK" if b else "NO"
        crt_s = "/MT" if r.static_crt else "DYN"
        print(
            f"{bname:32s} {r.size_bytes:9,d} {yn(r.is_x64):>3s} {yn(r.aslr):>4s} {yn(r.high_entropy_va):>4s} "
            f"{yn(r.dep):>3s} {yn(r.cfg):>3s} {yn(r.cet_compat):>3s} {crt_s:>4s} {r.vzeroupper_count:4d} "
            f"{r.avx2_status:>20s} {r.dxbc_count:4d}"
        )
        for iss in r.issues:
            print(f"    [ERR ] {iss}")
        for w in r.warnings:
            print(f"    [WARN] {w}")

    print("-" * len(hdr))
    print(f"Summary: {len(results)} binaries audited, {total_issues} hard issue(s).")

    if args.json:
        Path(args.json).write_text(
            json.dumps([asdict(r) for r in results], ensure_ascii=False, indent=2),
            encoding="utf-8",
        )
        print(f"JSON report written to: {args.json}")
    return 1 if total_issues > 0 else 0

def cmd_fix(args: argparse.Namespace) -> int:
    target = Path(args.path)
    if not target.exists():
        print(f"[ERROR] Path does not exist: {target}", file=sys.stderr)
        return 2
    files = [target] if target.is_file() else sorted(
        p for p in target.rglob("*") if p.is_file() and p.suffix.lower() in SCRIPT_EXTS
    )
    apply_mode = bool(args.apply)
    mode_lbl = "APPLY" if apply_mode else "DRY-RUN"
    print(f"=== PerfOpt Safe Auto-Optimizer ({mode_lbl}) on {target} ({len(files)} files) ===")
    changed_files = 0
    skipped_files = 0
    totals: Counter[str] = Counter()
    for fp in files:
        changed, cnt, diff_s = fix_single_script(fp, apply=apply_mode)
        if cnt.get("_skip_non_utf8"):
            skipped_files += 1
            print(f"  [SKIP: non-UTF-8] {fp.name}")
            continue
        if changed:
            changed_files += 1
            totals.update(cnt)
            print(f"  [{'FIXED' if apply_mode else 'WOULD FIX'}] {fp.name}: {dict(cnt)}")
            if not apply_mode and diff_s and changed_files <= 5:
                print(diff_s[:800])
    print(f"Done ({mode_lbl}): {changed_files} file(s) affected, {skipped_files} skipped | Changes: {dict(totals)}")
    return 0

def cmd_report(args: argparse.Namespace) -> int:
    target = Path(args.path)
    if not target.exists():
        print(f"[ERROR] Path does not exist: {target}", file=sys.stderr)
        return 2

    files, findings, shader_results, meta = run_audit_scripts(
        target, use_fxc=(not args.no_fxc), jobs=args.jobs
    )
    bin_results = run_audit_binaries(target)

    by_rule = Counter(f.rule for f in findings)
    by_sev = Counter(f.severity for f in findings)
    file_score: Counter[str] = Counter()
    file_rules: dict[str, Counter[str]] = defaultdict(Counter)
    sev_weight = {"CRITICAL": 12, "HIGH": 5, "MEDIUM": 2, "LOW": 1, "INFO": 0}
    for f in findings:
        file_score[f.file] += sev_weight[f.severity]
        file_rules[f.file][f.rule] += 1

    bin_total = max(1, len(bin_results))
    bin_clean = sum(1 for b in bin_results if not b.issues)
    bin_score = int(round(100.0 * bin_clean / bin_total)) if bin_results else 100

    hlsl_score = 100
    if meta["shaders_found"] > 0:
        hlsl_fail = meta["fxc_failed"] + by_rule.get("HL001", 0)
        hlsl_score = max(0, int(round(100.0 * (1.0 - hlsl_fail / max(1, meta["shaders_found"])))))

    n_files = max(1, meta["files_scanned"])
    gpu_bad_files = len({f.file for f in findings if f.rule in ("GPU01", "GPU02")})
    lj_bad_files = len({f.file for f in findings if f.rule in ("LJ001", "LJ002", "LJ004", "SBX01")})
    gpu_score = max(0, int(round(100.0 * (1.0 - gpu_bad_files / n_files))))
    lj_score = max(0, int(round(100.0 * (1.0 - lj_bad_files / n_files))))
    overall = int(round(0.30 * bin_score + 0.30 * hlsl_score + 0.20 * lj_score + 0.20 * gpu_score))

    now_s = datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    lines: list[str] = []
    lines.append("# PerfOpt Health & Optimization Scorecard")
    lines.append("")
    lines.append(f"- **Target**: `{target}`")
    lines.append(f"- **Generated**: {now_s}")
    lines.append(f"- **Overall Score**: **{overall} / 100**")
    lines.append("")
    lines.append("## 1. Executive Scorecard")
    lines.append("")
    lines.append("| Dimension | Score | Key Metric |")
    lines.append("|---|---:|---|")
    lines.append(f"| Native PE64 Hardening (CFG/CET/IAT/ISA) | **{bin_score}/100** | {bin_clean}/{len(bin_results)} binaries pass all hard gates |")
    fxc_metric = (
        f"{meta['fxc_passed']}/{meta['shaders_found']} shaders pass fxc /WX /Ges /O3"
        if meta["fxc_used"] else f"{meta['shaders_found']} shaders (static check only)"
    )
    lines.append(f"| HLSL `0x00048800` Strictness & FP16 Safety | **{hlsl_score}/100** | {fxc_metric} |")
    lines.append(f"| LuaJIT 2.1 Trace Hygiene | **{lj_score}/100** | {lj_bad_files}/{meta['files_scanned']} files with trace aborts/unbatched loops |")
    lines.append(f"| GPU Zero-Readback Hygiene | **{gpu_score}/100** | {gpu_bad_files}/{meta['files_scanned']} files with CPU readbacks/per-pixel CS |")
    lines.append("")

    lines.append("## 2. Native Binary Hardening & AVX2 ISA Matrix")
    lines.append("")
    if bin_results:
        lines.append("| Binary | Size | x64 | ASLR | HEVA | DEP | CFG | CET | CRT | Exports | VZU | AVX2 ISA Status | DXBC |")
        lines.append("|---|---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|:---:|---:|---|---:|")
        for b in bin_results:
            yn = lambda v: "YES" if v else "**NO**"
            exp_ok = "OK" if not b.missing_primary else "**MISS**"
            crt_s = "/MT" if b.static_crt else "**DYN**"
            lines.append(
                f"| `{Path(b.file).name}` | {b.size_bytes:,} B | {yn(b.is_x64)} | {yn(b.aslr)} | "
                f"{yn(b.high_entropy_va)} | {yn(b.dep)} | {yn(b.cfg)} | {yn(b.cet_compat)} | "
                f"{crt_s} | {exp_ok} ({len(b.lifecycle_exports)}/6) | {b.vzeroupper_count} | "
                f"`{b.avx2_status}` | {b.dxbc_count} |"
            )
    else:
        lines.append("_No native `.mod2`/`.aux2`/`.auf2`/`.aui2`/`.auo2` binaries found._")
    lines.append("")

    lines.append("## 3. Script Corpus Audit Summary")
    lines.append("")
    lines.append(f"- **Scripts Scanned**: {meta['files_scanned']} (UTF-8 BOM files: {meta['bom_files']})")
    lines.append(f"- **Embedded HLSL Shaders**: {meta['shaders_found']}")
    lines.append(
        f"- **Findings by Severity**: CRITICAL={by_sev['CRITICAL']}, HIGH={by_sev['HIGH']}, "
        f"MEDIUM={by_sev['MEDIUM']}, LOW={by_sev['LOW']}, INFO={by_sev['INFO']}"
    )
    lines.append("")
    lines.append("| Rule | Count | Description |")
    lines.append("|---|---:|---|")
    rule_desc = {
        "SBX01": "Sandbox-stripped `os.*` / `debug.*` / `ffi.C`",
        "ENC01": "Invalid UTF-8 encoding",
        "ENC02": "UTF-8 BOM present",
        "DISC01": "Script nested >1 folder deep under `Script/` (ignored by AviUtl2)",
        "LJ001": "LuaJIT hard trace abort: `BC_FNEW` closure inside loop",
        "LJ002": "LuaJIT hard trace abort: `next()` or mid-array `table.insert/remove`",
        "LJ003": "LuaJIT trace stitch: AviUtl2 C-global `AND`/`OR`/`XOR`/`SHIFT` in loop",
        "LJ004": "LuaJIT trace stitch + draw churn: scalar `obj.drawpoly` in loop",
        "GPU01": "Per-pixel `obj.getpixel`/`putpixel`/`copypixel` inside loop",
        "GPU02": "CPU<->GPU staging readback (`getpixeldata`/`putpixeldata`)",
        "GPU03": "Self-aliasing `obj.pixelshader(..., 'object', 'object')` in loop",
        "GC001": "Unhoisted global `math.*` inside loop",
        "GC002": "`math.pow(x, 2/3/0.5)` optimizable to multiply/sqrt",
        "NAN01": "NaN-unsafe non-negated bounds check (`x < 0 or x >= w`)",
        "NAN02": "`math.min/max` with division (LuaJIT SSE NaN pass-through risk)",
        "HL001": "HLSL signed `int` div/mod (`X3556` fatal under `0x00048800`)",
        "HL002": "HLSL FP16 NaN/Inf sanitization hygiene",
        "HL003": "HLSL `fxc.exe /WX /Ges /O3` strict compile failure",
    }
    for rule, cnt in by_rule.most_common():
        lines.append(f"| `{rule}` | {cnt} | {rule_desc.get(rule, '')} |")
    lines.append("")

    lines.append("## 4. Top-20 Optimization Hotspot Scripts")
    lines.append("")
    lines.append("| Rank | Script | Impact Score | Triggered Rules |")
    lines.append("|---:|---|---:|---|")
    for rank, (fpath, sc) in enumerate(file_score.most_common(20), 1):
        rtxt = ", ".join(f"`{r}`x{c}" for r, c in file_rules[fpath].most_common(5))
        lines.append(f"| {rank} | `{fpath}` | {sc} | {rtxt} |")
    lines.append("")

    out_path = Path(args.output)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"Scorecard written to: {out_path} (Overall Score: {overall}/100)")
    return 0

def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        prog="perfopt_cli.py",
        description="PerfOpt Layer 4: Static Script/HLSL/PE Auditor, Auto-Optimizer & Scorecard CLI for AviUtl2",
    )
    sub = p.add_subparsers(dest="cmd", required=True)

    p_as = sub.add_parser("audit-scripts", help="Audit AviUtl2 scripts (.anm2/.obj2/.lua) and embedded HLSL shaders")
    p_as.add_argument("path", help="Directory or single script file to audit")
    p_as.add_argument("--no-fxc", action="store_true", help="Skip real fxc.exe /WX /Ges /O3 HLSL compilation")
    p_as.add_argument("--jobs", type=int, default=8, help="Parallel worker count for fxc.exe (default: 8)")
    p_as.add_argument("--severity", default="LOW", choices=list(SEVERITY_RANK.keys()), help="Minimum severity to show")
    p_as.add_argument("--max-findings", type=int, default=40, help="Maximum individual findings to print")
    p_as.add_argument("--json", help="Optional path to export JSON results")
    p_as.set_defaults(func=cmd_audit_scripts)

    p_ab = sub.add_parser("audit-binaries", help="Audit x64 .mod2/.aux2/.auf2/.aui2/.auo2 PE hardening & AVX2 isolation")
    p_ab.add_argument("path", help="Directory or single binary to audit")
    p_ab.add_argument("--json", help="Optional path to export JSON results")
    p_ab.set_defaults(func=cmd_audit_binaries)

    p_fix = sub.add_parser("fix", help="Run safe automated LuaJIT/NaN/BOM fixes")
    p_fix.add_argument("path", help="Directory or single script file to fix")
    grp = p_fix.add_mutually_exclusive_group()
    grp.add_argument("--dry-run", action="store_true", default=True, help="Preview changes without modifying files (default)")
    grp.add_argument("--apply", action="store_true", help="Apply safe fixes in-place (UTF-8 without BOM)")
    p_fix.set_defaults(func=cmd_fix)

    p_rep = sub.add_parser("report", help="Generate complete Markdown health & optimization scorecard")
    p_rep.add_argument("path", help="Root directory to audit")
    p_rep.add_argument("-o", "--output", required=True, help="Output Markdown report path")
    p_rep.add_argument("--no-fxc", action="store_true", help="Skip real fxc.exe compilation")
    p_rep.add_argument("--jobs", type=int, default=8, help="Parallel worker count for fxc.exe")
    p_rep.set_defaults(func=cmd_report)

    return p

def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    return args.func(args)

if __name__ == "__main__":
    sys.exit(main())
