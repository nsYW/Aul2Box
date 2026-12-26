# Contributing to Aul2Box

Thank you for your interest in contributing to **Aul2Box** for AviUtl ExEdit2 (AviUtl2). Every pull request — whether a bug fix, HLSL shader improvement, new Script2 effect, localization update, or documentation refinement — is welcome.

---

## 1. Prerequisites

- **OS**: Windows 10/11 x64
- **Toolchain**: Visual Studio 2022/2026 (or Build Tools for Visual Studio) with **Desktop development with C++** (x64 MSVC) and **Windows 10/11 SDK** (providing `fxc.exe` and D3D11 headers)
- **Build Tools**: CMake >= 3.22 and Ninja (bundled with Visual Studio CMake tools or installed on `PATH`)
- **Python**: Python >= 3.10 (optional `pip install pefile` for PE security auditing)
- **AviUtl2** *(optional for live runtime tests)*: AviUtl ExEdit2 x64 (set `AVIUTL2_DIR` or pass `--luajit <path-to-luaJIT.dll>`)

---

## 2. Building & Testing Locally

```powershell
# 1. Configure & build all 10 native binaries + test suites in parallel
.\Tools\build_all.ps1 -RunTests

# 2. Run the full 4-gate verification & headless D3D11 visual regression suite
python Tools\verify_all.py

# 3. Audit PE security hardening & AVX2 ISA isolation
python Tools\perfopt_cli.py audit-binaries Plugin
python Tools\perfopt_cli.py audit-binaries Script\aul2box_core.mod2

# 4. Build & validate all 4 .au2pkg.zip installers
python Tools\package_au2pkg.py --version v1.0.0 --out-dir dist --sha256

# 5. Live-link your Git clone into AviUtl2 for instant hot-reload script development
.\Tools\install_aul2box.ps1 -DevLink
```

To build a single plugin quickly during iteration:

```powershell
.\Tools\build_all.ps1 -Target ParticleFX
```

---

## 3. Architecture & Engineering Standards

### Native C++20 & Direct3D 11 (`.aux2` / `.mod2`)
- **Zero Binary Hooks**: Use only official `ThirdParty/aviutl2_sdk` C-ABI interfaces (`RequiredVersion() == 2003500`, runtime version gating for newer tail extensions). Never hook `aviutl2.exe` or rely on private offsets.
- **Compiler & Security Hardening**: All targets must build with **0 warnings under `/W4 /WX`**, static CRT (`/MT`), `/GS /sdl /guard:cf`, and `/DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT /GUARD:CF /CETCOMPAT`.
- **AVX2 Isolation**: Isolate `/arch:AVX2` strictly to `*_avx2.cpp` translation units guarded by runtime `CPUID` + `XGETBV` checks so non-AVX2 code paths never emit unguarded VEX instructions.
- **D3D11 Context Discipline**: Wrap every `func_proc_video` GPU pass in `aul2box_bus::D3D11StateGuard` (`NativeSrc/PublicSDK/d3d11_state_guard.hpp`). Never call `ID3D11DeviceContext::ClearState()` on AviUtl2's shared context.
- **Zero COM / Handle Leaks**: Native GPU tests must verify `0` D3D11 Debug Layer warnings/errors and `ctx_rc == 0 && dev_rc == 0` on shutdown, with automatic `D3D_DRIVER_TYPE_WARP` fallback for CI.
- **Zero Pinning on Cross-Plugin Bus**: Use [`NativeSrc/PublicSDK/aul2box_bus.hpp`](NativeSrc/PublicSDK/aul2box_bus.hpp) (`GetModuleHandleW` + `GetProcAddress` only — never `LoadLibraryW` on sibling plugins so `.au2pkg` hot-uninstall is never blocked).

### Script2 & Embedded HLSL 5.0 (`Script/`)
- **Encoding & Line Endings**: Strict **UTF-8 without BOM** and **LF (`\n`)** line endings (CRLF is only for `.bat` files).
- **Folder Depth**: Respect AviUtl2's maximum 1-level subfolder rule (`Script/<Folder>/*.{anm2,obj2,cam2,scn2,tra2}`).
- **Strict HLSL 5.0**: Every `--[[pixelshader@...]]` and `--[[computeshader@...]]` must compile cleanly under `fxc.exe /WX /Ges /O3` and guard outputs against NaN/Inf (`asuint` finiteness checks / `clamp`).
- **NaN-Safe LuaJIT**: TrackBar values can be manually overridden outside nominal bounds; sanitize parameters before division/log/sqrt and avoid global table leaks (`local` everywhere).
- **Unique Global Keys**: Verify 0 duplicate effect keys (`Section@FileStem`) across the suite and against built-in AviUtl2 `script.*2` files via `Tools/au2_sync_check.py`.

### 4-Language Localization (`Language/`) & Documentation (`Docs/`)
- Use concise Japanese base labels in scripts/plugins and provide matching translations in all 4 differential `.aul2` files (`Default`, `English`, `简体中文`, `한국어`). Never create or modify AviUtl2's base `Default.aul2` / `English.aul2` / `简体中文.aul2` / `한국어.aul2`.
- Keep documentation free of machine-specific private paths and verify all relative Markdown links/anchors pass `Tools/verify_all.py`.

---

## 4. Pull Request Checklist

Before opening a pull request, confirm:
- [ ] `.\Tools\build_all.ps1 -RunTests` builds with 0 warnings and all CTest suites pass.
- [ ] `python Tools\verify_all.py` reports `OVERALL=ALL PASS`.
- [ ] `python Tools\package_au2pkg.py --version v0.0.0-dev --out-dir dist` validates all 4 tiers with `errors=0 | warnings=0` (do not commit generated `*.au2pkg.zip` or `*.aux2`/`*.mod2` binaries).
- [ ] Any new user-facing controls are added to all 4 `.aul2` language packs and documented.
- [ ] Changes to `CHANGELOG.md` (if user-visible) are summarized clearly in the PR description.
